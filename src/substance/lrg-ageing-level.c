/* lrg-ageing-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What things of a level that age and are heated do to each other: each of it is a choice of
 * the parts "decay" and "heat" that is off until somebody says so.  All that share a world
 * hang on it in one list, which the first of them goes through in each step.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-component-private.h"
#include "lrg-ageing-join.h"
#include "lrg-ageing-private.h"
#include "lrg-condition-component.h"
#include "lrg-condition-private.h"
#include "lrg-heating-join.h"
#include "lrg-substance-library.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"
#include "../destruction/lrg-fire-component.h"
#include "../liquid/lrg-liquid-renderer.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define STEFAN   (5.670374e-8)
#define LOOK_FOR (0.25)          /* s between looks for who is near whom */

typedef struct
{
	LrgAgeingComponent *a, *b;       /* not owned: they leave the list when they go */
	gdouble             touches;     /* m2 */
	gdouble             sees;        /* m2 of the one that the other fills of what it sees */
	guint               face_a, face_b;    /* 2: both */
} Pair;

typedef struct
{
	GPtrArray *members;
	GArray    *pairs;
	guint      round;
	gdouble    wait;
} Level;

static GQuark
level_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-ageing-of-level");
	return quark;
}

static void
level_free (gpointer data)
{
	Level *level = data;

	g_ptr_array_unref (level->members);
	g_array_unref (level->pairs);
	g_free (level);
}

static Level *
level_of (LrgWorld3D *world,
          gboolean    make)
{
	Level *level = g_object_get_qdata (G_OBJECT (world), level_quark ());

	if (level == NULL && make)
	{
		level = g_new0 (Level, 1);
		level->members = g_ptr_array_new ();
		level->pairs = g_array_new (FALSE, FALSE, sizeof (Pair));
		g_object_set_qdata_full (G_OBJECT (world), level_quark (), level, level_free);
	}
	return level;
}

static const gdouble *
values_of (LrgAgeingComponent *self)
{
	return _lrg_ageing_settings_get_values (self->settings);
}

static LrgEntity3D *
entity_of (LrgAgeingComponent *self)
{
	return lrg_component_get_entity (LRG_COMPONENT (self));
}

/* How large a thing is and how it lies. */
typedef struct
{
	gfloat  min[3], max[3];      /* of the box around it in the world */
	gfloat  size[3];             /* along its own axes, m */
	gfloat  middle[3];           /* in the world */
	gfloat  thin[3];             /* its thinnest axis there: from its face 1 to its face 0 */
	guint   k;                   /* which of its own that is */
} Box;

/* FALSE for a thing that is nowhere to be seen or felt.  What is drawn says how large it is,
 * or a collider that is a box: other colliders know only a ball around them. */
static gboolean
box_of (LrgAgeingComponent *self,
        Box                *out)
{
	LrgEntity3D            *entity = entity_of (self);
	LrgComponent           *drawn = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	LrgColliderComponent3D *stands = entity != NULL ? (LrgColliderComponent3D *) lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D) : NULL;
	LrgBoundingBox3D        local;
	gfloat                  m[16];
	gfloat                  half[3], middle[3];
	guint                   k, c;

	if (drawn != NULL && LRG_COMPONENT_GET_CLASS (drawn)->get_bounds != NULL && LRG_COMPONENT_GET_CLASS (drawn)->get_bounds (drawn, &local) &&
	    local.max.x > local.min.x)
	{
		half[0] = 0.5f * (local.max.x - local.min.x);
		half[1] = 0.5f * (local.max.y - local.min.y);
		half[2] = 0.5f * (local.max.z - local.min.z);
		middle[0] = 0.5f * (local.max.x + local.min.x);
		middle[1] = 0.5f * (local.max.y + local.min.y);
		middle[2] = 0.5f * (local.max.z + local.min.z);
	}
	else if (stands != NULL && lrg_collider_component3d_get_kind (stands) == LRG_COLLIDER3D_BOX)
	{
		static const gchar * const halves[] = { "half-extent-x", "half-extent-y", "half-extent-z" };
		static const gchar * const offsets[] = { "offset-x", "offset-y", "offset-z" };

		for (k = 0; k < 3; k++)
			g_object_get (stands, halves[k], &half[k], offsets[k], &middle[k], NULL);
	}
	else
		return FALSE;
	lrg_entity3d_get_world_matrix (entity, m);
	out->k = 1;
	for (k = 0; k < 3; k++)
		out->size[k] = 2.0f * half[k] * sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);
	for (k = 0; k < 3; k++)
		if (out->size[k] < 0.999f * out->size[out->k])
			out->k = k;
	for (c = 0; c < 3; c++)
	{
		gfloat reach = 0.0f;

		out->middle[c] = m[12 + c];
		for (k = 0; k < 3; k++)
		{
			out->middle[c] += m[4 * k + c] * middle[k];
			reach += fabsf (m[4 * k + c]) * half[k];
		}
		out->min[c] = out->middle[c] - reach;
		out->max[c] = out->middle[c] + reach;
		out->thin[c] = m[4 * out->k + c] * 2.0f * half[out->k] / MAX (out->size[out->k], 1e-9f);
	}
	return out->size[(out->k + 1) % 3] > 0.0f && out->size[(out->k + 2) % 3] > 0.0f;
}

gdouble
_lrg_ageing_level_get_area (LrgAgeingComponent *self)
{
	Box box;

	if (self->area > 0.0)
		return self->area;
	return box_of (self, &box) ? MAX ((gdouble) box.size[(box.k + 1) % 3] * box.size[(box.k + 2) % 3], 1e-9) : 1.0;
}

/* ==========================================================================
 * Neighbours
 * ========================================================================== */

/* The face of @box that looks along @axis, up or down; 2 for an edge, which gives to both. */
static guint
face_to (const Box *box,
         guint      axis,
         gboolean   up)
{
	if (fabsf (box->thin[axis]) < 0.7f)
		return 2;
	return (box->thin[axis] > 0.0f) == up ? 0 : 1;
}

/* how @a and @b stand to each other */
static void
meet (Level              *level,
      LrgAgeingComponent *who_a,
      const Box          *a,
      LrgAgeingComponent *who_b,
      const Box          *b,
      gdouble             reach)
{
	gdouble gap[3], over = 1.0, apart = 0.0;
	guint   axis = 0;
	guint   beside = 0;
	guint   k;
	Pair    pair = { 0 };

	for (k = 0; k < 3; k++)
	{
		gap[k] = MAX (a->min[k] - b->max[k], b->min[k] - a->max[k]);
		if (gap[k] > gap[axis])
			axis = k;
		if (gap[k] > 0.0)
		{
			apart += gap[k] * gap[k];
			beside++;
		}
	}
	apart = sqrt (apart);
	if (apart > reach)
		return;
	for (k = 0; k < 3; k++)
		if (k != axis)
			/* where they do not face each other, the smaller of their sides sees the other askew */
			over *= gap[k] < 0.0 ? MIN (a->max[k], b->max[k]) - MAX (a->min[k], b->min[k]) : 0.5 * MIN (a->max[k] - a->min[k], b->max[k] - b->min[k]);
	if (!(over > 0.0))
		return;
	pair.a = who_a;
	pair.b = who_b;
	/* a hair apart is lying on it: colliders have a skin */
	if (apart < 0.004 && beside <= 1)
		pair.touches = over;
	else
		/* a square of that size seen from so far away */
		pair.sees = over / (1.0 + G_PI * apart * apart / over);
	pair.face_a = face_to (a, axis, a->middle[axis] < b->middle[axis]);
	pair.face_b = face_to (b, axis, a->middle[axis] > b->middle[axis]);
	g_array_append_val (level->pairs, pair);
}

typedef struct
{
	LrgAgeingComponent *who;
	Box                 box;
	gdouble             reach;
} Place;

static gint
by_left (gconstpointer a,
         gconstpointer b)
{
	const gfloat x = ((const Place *) a)->box.min[0], y = ((const Place *) b)->box.min[0];

	return x < y ? -1 : x > y ? 1 : 0;
}

static void
find_pairs (Level *level)
{
	g_autoptr(GArray) places = g_array_new (FALSE, FALSE, sizeof (Place));
	gdouble           far = 0.0;
	guint             i;
	guint             j;

	g_array_set_size (level->pairs, 0);
	for (i = 0; i < level->members->len; i++)
	{
		Place place;

		place.who = g_ptr_array_index (level->members, i);
		if (place.who->heating == NULL || !(values_of (place.who)[SET_NEIGHBOURS] > 0.0) || !box_of (place.who, &place.box))
			continue;
		place.reach = ageing_within (values_of (place.who)[SET_REACH], 0.0, 100.0);
		far = MAX (far, place.reach);
		g_array_append_val (places, place);
	}
	g_array_sort (places, by_left);
	for (i = 0; i < places->len; i++)
	{
		const Place *a = &g_array_index (places, Place, i);

		for (j = i + 1; j < places->len; j++)
		{
			const Place *b = &g_array_index (places, Place, j);

			if (b->box.min[0] > a->box.max[0] + far)
				break;
			meet (level, a->who, &a->box, b->who, &b->box, MAX (MIN (a->reach, b->reach), 0.005));
		}
	}
}

/* Conduction where two touch and light between those that see each other, by the hotter
 * sides; what flames of the one shine at the other the air does not get. */
static void
warm_pair (const Pair *pair,
           gdouble     dt)
{
	LrgAgeingComponent *who[2] = { pair->a, pair->b };
	const guint         face[2] = { pair->face_a, pair->face_b };
	gdouble             by, area[2];
	guint               i, k;

	if (pair->a->heating == NULL || pair->b->heating == NULL)
		return;
	/* most of them are as warm as each other: nothing to be reckoned */
	for (i = 0; i < 2; i++)
		for (k = 0; k < 2; k++)
			if (lrg_heating_is_burning (who[i]->heating, k, NULL) ||
			    fabs (lrg_heating_get_face_temperature (pair->a->heating, i) - lrg_heating_get_face_temperature (pair->b->heating, k)) > 0.1)
				goto differ;
	return;
differ:
	by = MIN (values_of (pair->a)[SET_NEIGHBOURS], values_of (pair->b)[SET_NEIGHBOURS]);
	if (!(by > 0.0))
		return;
	area[0] = _lrg_ageing_level_get_area (pair->a);
	area[1] = _lrg_ageing_level_get_area (pair->b);
	for (i = 0; i < 2; i++)
		for (k = 0; k < 2; k++)
		{
			const gdouble share = (face[0] == 2 ? 0.5 : face[0] == i ? 1.0 : 0.0) * (face[1] == 2 ? 0.5 : face[1] == k ? 1.0 : 0.0);
			gdouble       conducts, t[2];

			if (share <= 0.0)
				continue;
			conducts = share * by * pair->touches * MIN (values_of (pair->a)[SET_TOUCHING], values_of (pair->b)[SET_TOUCHING]);
			t[0] = lrg_heating_get_face_temperature (pair->a->heating, i);
			t[1] = lrg_heating_get_face_temperature (pair->b->heating, k);
			/* rough, sooty things see each other nearly black */
			conducts += share * by * pair->sees * 0.8 * STEFAN * (t[0] * t[0] + t[1] * t[1]) * (t[0] + t[1]);
			(void) _lrg_heating_exchange (pair->a->heating, i, area[0], pair->b->heating, k, area[1], conducts, dt);
		}
	for (i = 0; i < 2 && pair->sees > 0.0; i++)
	{
		LrgAgeingComponent *burns = who[i];
		LrgAgeingComponent *other = who[1 - i];

		for (k = 0; k < 2; k++)
		{
			gdouble watts;

			if (!lrg_heating_is_burning (burns->heating, k, &watts) || !(watts > 0.0))
				continue;
			/* half of it goes the other way */
			_lrg_heating_shine_at (burns->heating, area[i], other->heating, face[1 - i] == 2 ? k : face[1 - i], area[1 - i],
			                       by * 0.5 * values_of (burns)[SET_FLAME_SHARE] * watts * area[i] * MIN (pair->sees / area[i], 1.0) * dt);
		}
	}
}

static void
neighbours (LrgAgeingComponent *self,
            LrgWorld3D         *world,
            gdouble             dt)
{
	Level *level = level_of (world, TRUE);
	guint  i;

	if (!self->listed)
	{
		g_ptr_array_add (level->members, self);
		self->listed = TRUE;
		g_set_weak_pointer (&self->member_of, world);
		self->round = level->round;
		level->wait = 0.0;
		return;
	}
	if (self->round != level->round)
	{
		self->round = level->round;
		return;
	}
	/* its turn comes again: another step */
	self->round = ++level->round;
	level->wait -= dt;
	if (level->wait <= 0.0)
	{
		find_pairs (level);
		level->wait = LOOK_FOR;
	}
	for (i = 0; i < level->pairs->len; i++)
		warm_pair (&g_array_index (level->pairs, Pair, i), dt);
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

/* The faces of a thing in the fire of its level: that is looked for right before each of
 * them.  Where there is none, it stands in the air as it did. */
static void
in_fire (LrgAgeingComponent *self,
         LrgWorld3D         *world)
{
	LrgFireSystem *fire = lrg_fire_component_find (world);
	Box            box;
	gfloat         at[3];
	gfloat         way[3] = { 0.0f, 0.02f, 0.0f };
	gdouble        radius;
	guint          k, c;

	if (fire == NULL)
		return;
	lrg_entity3d_get_world_position (entity_of (self), at);
	if (box_of (self, &box))
		for (c = 0; c < 3; c++)
		{
			at[c] = box.middle[c];
			way[c] = box.thin[c] * (0.5f * box.size[box.k] + 0.02f);
		}
	radius = 0.5 * sqrt (_lrg_ageing_level_get_area (self));
	for (k = 0; k < 2; k++)
	{
		gdouble     where[3] = { at[0], at[1], at[2] };
		LrgHeatFace f;
		LrgHeatFace now;

		for (c = 0; c < 3; c++)
			where[c] += k == 0 ? way[c] : -way[c];
		lrg_heating_get_face (self->heating, k, &f);
		/* the air it had: that of its room is told anew after each step */
		if (self->in_fire[k])
		{
			f = self->calm[k];
			f.oxygen = self->calm[k].oxygen;
		}
		if (lrg_fire_system_sample_temperature (fire, where) > f.temperature + 5.0)
		{
			if (!self->in_fire[k])
				self->calm[k] = f;
			self->in_fire[k] = TRUE;
			lrg_heating_set_face (self->heating, k, &f);
			(void) lrg_heating_join_fire (self->heating, k, fire, where, radius);
			lrg_heating_get_face (self->heating, k, &now);
			/* a hall is seen through the flames, and what burns there uses the air up; EN 1991-1-2
			 * has the gas as black, which it is a metre deep */
			now.fall = f.fall;
			lrg_heating_set_face (self->heating, k, &now);
			continue;
		}
		if (self->in_fire[k])
			lrg_heating_set_face (self->heating, k, &self->calm[k]);
		self->in_fire[k] = FALSE;
		if (lrg_heating_is_burning (self->heating, k, NULL))
			lrg_fire_system_ignite (fire, where, radius, values_of (self)[SET_FLAME_HOT]);
	}
}

void
_lrg_ageing_level_before (LrgAgeingComponent *self,
                          LrgWorld3D         *world,
                          gdouble             dt)
{
	const gdouble *set;
	guint          k;

	if (world == NULL || self->heating == NULL)
		return;
	set = values_of (self);
	if (set[SET_NEIGHBOURS] > 0.0 || self->listed)
		neighbours (self, world, dt);
	if (set[SET_FIRES] > 0.0)
		in_fire (self, world);
	if (self->fall > 0.0)
		for (k = 0; k < 2; k++)
		{
			LrgHeatFace f;

			lrg_heating_get_face (self->heating, k, &f);
			if (f.fall != self->fall)
			{
				f.fall = self->fall;
				lrg_heating_set_face (self->heating, k, &f);
			}
		}
}

/* ==========================================================================
 * Melt
 * ========================================================================== */

/* the liquid of the level into whose box @at falls */
static LrgLiquidParticles *
liquid_below (LrgAgeingComponent *self,
              LrgWorld3D         *world)
{
	g_autoptr(GObject)           last = g_weak_ref_get (&self->liquid);
	LrgLiquidParticlesComponent *component = (LrgLiquidParticlesComponent *) last;

	if (component != NULL && lrg_component_get_enabled (LRG_COMPONENT (component)) && lrg_component_get_world3d (LRG_COMPONENT (component)) == world)
		return lrg_liquid_particles_component_get_particles (component);
	if (self->liquid_wait > 0)
	{
		self->liquid_wait--;
		return NULL;
	}
	self->liquid_wait = 30;
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
		Box                  own;
		guint                i;

		if (!box_of (self, &own))
			return NULL;
		for (i = 0; i < all->len; i++)
		{
			LrgEntity3D     *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
			LrgBoundingBox3D box;
			gfloat           size[3], where[3];

			if (entity == NULL || !lrg_component_get_enabled (g_ptr_array_index (all, i)))
				continue;
			g_object_get (g_ptr_array_index (all, i), "size-x", &size[0], "size-y", &size[1], "size-z", &size[2], NULL);
			lrg_entity3d_get_world_position (entity, where);
			box.min.x = where[0] - 0.5f * size[0];
			box.max.x = where[0] + 0.5f * size[0];
			box.min.z = where[2] - 0.5f * size[2];
			box.max.z = where[2] + 0.5f * size[2];
			/* over it is enough: what falls gets there */
			if (box.max.x < own.min[0] || box.min.x > own.max[0] || box.max.z < own.min[2] || box.min.z > own.max[2] || where[1] - 0.5f * size[1] > own.max[1])
				continue;
			g_weak_ref_set (&self->liquid, g_ptr_array_index (all, i));
			memcpy (self->liquid_at, where, sizeof where);
			memcpy (self->liquid_size, size, sizeof size);
			return lrg_liquid_particles_component_get_particles (g_ptr_array_index (all, i));
		}
	}
	return NULL;
}

/* Where the next of it falls from: along the lower edge, here and there. */
static void
lip_of (LrgAgeingComponent *self,
        gfloat             *out)
{
	Box   box;
	guint k;

	if (!box_of (self, &box))
	{
		lrg_entity3d_get_world_position (entity_of (self), out);
		return;
	}
	self->drip++;
	for (k = 0; k < 3; k += 2)
	{
		/* evenly spread and never in a row (Weyl) */
		const gdouble way = fmod (self->drip * (k == 0 ? 0.6180339887498949 : 0.7548776662466927), 1.0);

		out[k] = box.min[k] + (box.max[k] - box.min[k]) * (gfloat) (0.1 + 0.8 * way);
	}
	out[1] = box.min[1] - 0.01f;
}

static void
run_into (LrgAgeingComponent *self,
          LrgLiquidParticles *particles)
{
	gfloat lip[3];
	guint  k;
	const gfloat   cell = lrg_liquid_particles_get_cell_size (particles);
	gdouble        temperature;
	const gdouble *ready = _lrg_heating_get_ready (self->heating, &temperature);

	if (!(ready[0] + ready[1] > 0.0))
		return;
	/* it is another box, or was made anew */
	if (self->liquid_known != particles || self->melt == 0 || self->melt > lrg_liquid_particles_get_n_liquids (particles))
	{
		g_autoptr(LrgLiquid) melt = lrg_heating_create_melt (self->heating, FALSE);
		g_autoptr(LrgLiquid) slag = NULL;

		if (melt == NULL)
			return;
		self->melt = lrg_liquid_particles_add_liquid (particles, melt) + 1;
		self->slag = self->melt;
		if (ageing_or (_lrg_heating_ask_cold (self->heating, "slag-share"), 0.0) > 0.0)
			slag = lrg_heating_create_melt (self->heating, TRUE);
		if (slag != NULL)
			self->slag = lrg_liquid_particles_add_liquid (particles, slag) + 1;
		self->liquid_known = particles;
		if (self->melt > lrg_liquid_particles_get_n_liquids (particles))
		{
			/* no room for one more liquid */
			self->melt = 0;
			return;
		}
	}
	lip_of (self, lip);
	for (k = 0; k < 3; k++)
		lip[k] = CLAMP (lip[k], self->liquid_at[k] - 0.5f * self->liquid_size[k] + 2.0f * cell, self->liquid_at[k] + 0.5f * self->liquid_size[k] - 2.0f * cell);
	(void) lrg_heating_pour (self->heating, particles, self->melt - 1, self->slag - 1, lip, 1.5f * cell, _lrg_ageing_level_get_area (self));
}

/* the floor under a thing: what stands there, or as low as it reaches itself */
static void
floor_below (LrgAgeingComponent *self,
             LrgWorld3D         *world,
             gfloat             *out)
{
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LrgDynamicsWorld      *physics = lrg_world3d_get_physics (world);
	LrgRigidBodyComponent *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity_of (self), LRG_TYPE_RIGID_BODY_COMPONENT);
	Box                    box;
	LrgRayHit              hit;

	lrg_entity3d_get_world_position (entity_of (self), out);
	if (box_of (self, &box))
	{
		out[0] = box.middle[0];
		out[1] = box.min[1];
		out[2] = box.middle[2];
	}
	if (physics != NULL && lrg_dynamics_world_raycast (physics, out, down, 100.0f, G_MAXUINT32, body != NULL ? lrg_rigid_body_component_get_body_id (body) : G_MAXUINT, &hit))
		out[1] -= hit.fraction;
}

/* What burns or sets below a thing that is seen is seen too: a flat disc that has the colour of what is in it */
static void
show_pool (LrgAgeingComponent *self,
           LrgWorld3D         *world)
{
	static const gchar * const names[] = { "red", "green", "blue" };
	LrgHeating                *inside = lrg_melt_pool_get_heating (self->pool);
	const gdouble              area = lrg_melt_pool_get_area (self->pool);
	const gdouble              deep = lrg_melt_pool_get_depth (self->pool);
	LrgMeshRendererComponent  *drawn;
	gfloat                     at[3], size[3];
	gfloat                     color[3];
	guint                      c;

	if (lrg_entity3d_get_component (entity_of (self), LRG_TYPE_MESH_RENDERER_COMPONENT) == NULL)
		return;
	if (self->pool_seen == NULL)
	{
		g_autoptr(LrgMeshRendererComponent) disc = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
		g_autoptr(LrgMaterial)              material = lrg_material_new ();
		g_autofree gchar                   *name = g_strdup_printf ("%s (pool)", lrg_entity3d_get_name (entity_of (self)) != NULL ? lrg_entity3d_get_name (entity_of (self)) : "melt");

		g_object_set (disc, "radius", 1.0f, "height", 1.0f, NULL);
		lrg_mesh_renderer_component_set_material (disc, G_OBJECT (material));
		self->pool_seen = lrg_entity3d_new ();
		lrg_entity3d_set_name (self->pool_seen, name);
		lrg_entity3d_add_component (self->pool_seen, LRG_COMPONENT (disc));
		lrg_world3d_add_entity (world, self->pool_seen);
	}
	drawn = (LrgMeshRendererComponent *) lrg_entity3d_get_component (self->pool_seen, LRG_TYPE_MESH_RENDERER_COMPONENT);
	size[0] = size[2] = (gfloat) sqrt (area / G_PI);
	size[1] = (gfloat) MAX (deep, 2e-4);
	lrg_entity3d_set_scale (self->pool_seen, size);
	at[0] = self->pool_at[0];
	at[1] = self->pool_at[1] + 0.5f * size[1];
	at[2] = self->pool_at[2];
	lrg_entity3d_set_position (self->pool_seen, at);
	if (drawn == NULL || !LRG_IS_MATERIAL (lrg_mesh_renderer_component_get_material (drawn)))
		return;
	for (c = 0; c < 3; c++)
		color[c] = (gfloat) lrg_heating_ask (inside, names[c], AGEING_ROOM, 0.0, 0.0);
	lrg_material_set_base_color (LRG_MATERIAL (lrg_mesh_renderer_component_get_material (drawn)), color[0], color[1], color[2], 1.0f);
	lrg_material_set_roughness (LRG_MATERIAL (lrg_mesh_renderer_component_get_material (drawn)), lrg_heating_get_molten_share (inside) > 0.5 ? 0.12f : 0.6f);
}

static void
lie_below (LrgAgeingComponent *self,
           LrgWorld3D         *world,
           LrgAirGas          *gas,
           guint               room,
           gdouble             dt)
{
	LrgHeatFace above;
	gdouble     slag, temperature, melt;
	gboolean    burns = lrg_heating_is_burning (self->heating, 0, NULL) || lrg_heating_is_burning (self->heating, 1, NULL);

	melt = lrg_heating_take_melt (self->heating, &slag, &temperature);
	if (self->pool == NULL)
	{
		LrgSubstance *stuff = lrg_substance_library_get (lrg_substance_library_get_default (), self->material, NULL);

		if (!(melt + slag > 0.0) || stuff == NULL)
			return;
		self->pool = lrg_melt_pool_new (stuff, 0.0);
		lrg_melt_pool_set_settings (self->pool, self->settings);
		floor_below (self, world, self->pool_at);
	}
	/* slag stays with it: it lies on it all the same */
	lrg_melt_pool_add (self->pool, (melt + slag) * _lrg_ageing_level_get_area (self), temperature, burns);
	/* it lies in the air its thing has, and in the fire that is there */
	lrg_heating_get_face (self->heating, 1, &above);
	if (self->in_fire[1])
		above = self->calm[1];
	above.flux = above.touch = 0.0;
	if (values_of (self)[SET_FIRES] > 0.0 && lrg_fire_component_find (world) != NULL)
	{
		LrgFireSystem *fire = lrg_fire_component_find (world);
		const gdouble  where[3] = { self->pool_at[0], self->pool_at[1] + 0.05, self->pool_at[2] };
		const gdouble  there = lrg_fire_system_sample_temperature (fire, where);

		if (there > above.temperature + 5.0)
		{
			above.temperature = above.radiant = there;
			above.transfer = values_of (self)[SET_FIRE_TRANSFER];
			above.flame = there > 700.0;
		}
		if (lrg_melt_pool_get_heating (self->pool) != NULL && lrg_heating_is_burning (lrg_melt_pool_get_heating (self->pool), 0, NULL))
			lrg_fire_system_ignite (fire, where, sqrt (lrg_melt_pool_get_area (self->pool) / G_PI), values_of (self)[SET_FLAME_HOT]);
	}
	lrg_melt_pool_set_around (self->pool, &above, AGEING_ROOM, 50.0);
	lrg_melt_pool_advance (self->pool, dt);
	if (gas != NULL && lrg_melt_pool_get_heating (self->pool) != NULL)
		(void) lrg_heating_join_air (lrg_melt_pool_get_heating (self->pool), gas, room, lrg_melt_pool_get_area (self->pool));
	show_pool (self, world);
}

void
_lrg_ageing_level_load_pool (LrgAgeingComponent *self,
                             const gchar        *text)
{
	g_clear_object (&self->pool);
	if (text != NULL)
	{
		LrgSubstance *stuff = lrg_substance_library_get (lrg_substance_library_get_default (), self->material, NULL);
		LrgWorld3D   *world = lrg_component_get_world3d (LRG_COMPONENT (self));

		if (stuff == NULL || self->settings == NULL || world == NULL)
			return;
		self->pool = lrg_melt_pool_new (stuff, 0.0);
		lrg_melt_pool_set_settings (self->pool, self->settings);
		if (!lrg_melt_pool_load (self->pool, text))
			g_clear_object (&self->pool);
		floor_below (self, world, self->pool_at);
	}
}

/* ==========================================================================
 * What it was through
 * ========================================================================== */

static LrgConditionComponent *
condition_beside (LrgAgeingComponent *self)
{
	LrgEntity3D *entity = entity_of (self);

	return entity != NULL ? (LrgConditionComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT) : NULL;
}

/* so much more of a channel, all over it */
static void
tell_more (LrgConditionComponent *beside,
           const gchar           *name,
           gdouble                more,
           gboolean               level)
{
	const LrgCondition *condition = lrg_condition_component_get_condition (beside);

	if (condition != NULL && more != 0.0)
		(void) lrg_condition_component_happen (beside, name, NULL, 0.0, level ? more : more * lrg_condition_get_area (condition));
}

void
_lrg_ageing_level_look (LrgAgeingComponent *self,
                        gdouble             time)
{
	LrgConditionComponent *beside = values_of (self)[SET_OWN_CONDITION] > 0.0 ? condition_beside (self) : NULL;
	const LrgCondition    *condition = beside != NULL ? lrg_condition_component_get_condition (beside) : NULL;

	if (condition != NULL)
	{
		const gdouble mass = lrg_ageing_get_mass (self->ageing, NULL, NULL);
		const gint    water = lrg_condition_kinds_find_channel (_lrg_condition_get_kinds (condition), LRG_CONDITION_WATER);
		const gint    warmth = lrg_condition_kinds_find_channel (_lrg_condition_get_kinds (condition), LRG_CONDITION_TEMPERATURE);
		LrgEntity3D  *entity = entity_of (self);

		/* it knows how wet it is now, but not how it was all through a year */
		if (time - lrg_ageing_get_time (self->ageing) <= 1.001 * 86400.0)
			_lrg_ageing_set_state (self->ageing, water >= 0 && mass > 0.0 && lrg_substance_part_is_on (G_OBJECT (entity), "soaking") ? lrg_condition_get (condition, (guint) water) / mass : NAN,
			                       warmth >= 0 && lrg_substance_part_is_on (G_OBJECT (entity), "heat") ? lrg_condition_get (condition, (guint) warmth) : NAN);
	}
	lrg_ageing_look (self->ageing, time);
	_lrg_ageing_set_state (self->ageing, NAN, NAN);
	if (condition != NULL)
		/* as fast as it: its metal, climate, paint and the zinc under it, and as many years by
		 * the second */
		_lrg_condition_component_age (beside, self->ageing, self->pace * LRG_YEAR);
}

void
_lrg_ageing_level_after (LrgAgeingComponent *self,
                         LrgWorld3D         *world,
                         LrgAirGas          *gas,
                         guint               room,
                         gdouble             dt)
{
	const gdouble *set;
	gdouble        warmth, lost;

	if (self->heating == NULL || entity_of (self) == NULL)
		return;
	set = values_of (self);
	if (world != NULL && self->fall > 0.0 && set[SET_MELTING] > 0.0)
	{
		LrgLiquidParticles *particles = set[SET_MELT_RUNS] > 0.0 ? liquid_below (self, world) : NULL;
		/* a liquid of the level does not burn: what burns goes into a pool that does */
		const gboolean      burns = isfinite (ageing_or (_lrg_heating_ask_cold (self->heating, "ignition-point"), HUGE_VAL));

		if (particles != NULL && !(burns && set[SET_POOLS] > 0.0))
			run_into (self, particles);
		else if (set[SET_POOLS] > 0.0)
			lie_below (self, world, gas, room, dt);
	}
	warmth = lrg_heating_get_temperature (self->heating, NAN);
	lost = _lrg_heating_get_lost (self->heating);
	/* when the fire is over, it goes on ageing as thin as it left it */
	if (self->ageing != NULL && lost > self->fire_took + 1e-7 && warmth < 400.0 && !lrg_heating_is_burning (self->heating, 0, NULL) &&
	    !lrg_heating_is_burning (self->heating, 1, NULL))
	{
		lrg_ageing_remove_coats (self->ageing);
		lrg_ageing_take (self->ageing, lost - self->fire_took);
		self->fire_took = lost;
	}
	if (set[SET_OWN_CONDITION] > 0.0)
	{
		LrgConditionComponent *beside = condition_beside (self);
		const LrgCondition    *condition = beside != NULL ? lrg_condition_component_get_condition (beside) : NULL;

		if (condition != NULL)
		{
			const gint channel = lrg_condition_kinds_find_channel (_lrg_condition_get_kinds (condition), LRG_CONDITION_TEMPERATURE);

			if (channel >= 0 && fabs (warmth - lrg_condition_get (condition, (guint) channel)) > 0.5)
				tell_more (beside, LRG_CONDITION_TEMPERATURE, warmth - lrg_condition_get (condition, (guint) channel), TRUE);
			if (lost > self->told[1] + 1e-6)
			{
				tell_more (beside, LRG_CONDITION_CHAR, lost - self->told[1], FALSE);
				self->told[1] = lost;
			}
		}
	}
}

/* ==========================================================================
 * What it still bears
 * ========================================================================== */

/* the share that years left: thinner from its faces and its edges, and rotten */
static void
years_left (LrgAgeingComponent *self,
            gdouble             half_width,        /* m; 0: not known */
            gdouble            *stiffness,
            gdouble            *moment)
{
	const gdouble was = lrg_ageing_get_new_thickness (self->ageing);
	/* what a fire took is the fire's */
	const gdouble now = MIN (lrg_ageing_get_thickness (self->ageing) + self->fire_took, was);
	const gdouble way = was > 0.0 ? now / was : 0.0;
	const gdouble wide = half_width > 0.0 ? MAX (1.0 - (was - now) / (2.0 * half_width), 0.0) : 1.0;
	static const gchar * const strengths[] = { "bending-strength", "tensile-strength" };
	LrgSubstance *stuff = lrg_substance_library_get (lrg_substance_library_get_default (), self->material, NULL);
	gdouble       strong = 1.0, stiff = 1.0;
	guint         i;

	for (i = 0; i < 2 && stuff != NULL; i++)
	{
		const gdouble fresh = lrg_substance_ask (stuff, strengths[i], AGEING_ROOM, 0.0, 0.0);

		if (!(fresh > 0.0) || !isfinite (fresh))
			continue;
		strong = ageing_within (lrg_ageing_ask (self->ageing, strengths[i], AGEING_ROOM, 0.0, 0.0) / fresh, 0.0, 1.0);
		break;
	}
	if (stuff != NULL)
	{
		const gdouble fresh = lrg_substance_ask (stuff, "stiffness", AGEING_ROOM, 0.0, 0.0);

		if (fresh > 0.0 && isfinite (fresh))
			stiff = ageing_within (lrg_ageing_ask (self->ageing, "stiffness", AGEING_ROOM, 0.0, 0.0) / fresh, 0.0, 1.0);
	}
	*stiffness *= stiff * way * way * way * wide;
	*moment *= strong * way * way * wide;
}

/* the share that heat leaves, layer by layer: asked again when it has got warmer by a few
 * degrees or lost a hundredth */
static void
heat_left (LrgAgeingComponent *self,
           gdouble             half_width,
           gdouble            *stiffness,
           gdouble            *moment)
{
	const gdouble warmth = lrg_heating_get_temperature (self->heating, NAN);
	const gdouble sound = lrg_heating_get_sound_thickness (self->heating);
	const gdouble lost = _lrg_heating_get_lost (self->heating);

	if (isnan (self->cold_moment))
	{
		g_autoptr(LrgHeating) cold = _lrg_heating_new_like (self->heating);

		self->cold_moment = lrg_heating_get_moment (cold);
		self->cold_bow = lrg_heating_get_bow (cold, 0.02 * self->cold_moment);
		self->asked_at = NAN;
	}
	if (!(self->cold_moment > 0.0))
		return;
	if (!(fabs (warmth - self->asked_at) < 4.0) || fabs (sound - self->asked_sound) > 0.01 * self->asked_sound)
	{
		const gdouble bears = lrg_heating_get_moment (self->heating);
		const gdouble small = 0.02 * MIN (bears, self->cold_moment);
		const gdouble flat = lrg_heating_get_bow (self->heating, 0.0);
		const gdouble bow = lrg_heating_get_bow (self->heating, small);

		self->asked_at = warmth;
		self->asked_sound = sound;
		self->bears = ageing_within (bears / self->cold_moment, 0.0, 1.0);
		/* without the bow that it has from being warmer on one side */
		self->stiff = isfinite (bow) && isfinite (flat) && fabs (bow - flat) > 0.0 && self->cold_bow > 0.0 ?
		              ageing_within (self->cold_bow / (0.02 * self->cold_moment) * small / fabs (bow - flat), 0.0, 1.0) : 0.0;
	}
	{
		const gdouble wide = half_width > 0.0 ? MAX (1.0 - lost / (2.0 * half_width), 0.0) : 1.0;

		*stiffness *= self->stiff * wide;
		*moment *= self->bears * wide;
	}
}

gboolean
_lrg_ageing_level_get_left (LrgEntity3D *entity,
                            gdouble     *out_stiffness,
                            gdouble     *out_moment)
{
	LrgAgeingComponent *self = (LrgAgeingComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT);
	const gdouble      *set;
	gdouble             half = 0.0;
	gdouble             stiffness, moment;
	Box                 box;

	*out_stiffness = *out_moment = 1.0;
	if (self == NULL || self->settings == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	set = values_of (self);
	if (!(set[SET_WEAKENS] > 0.0 && self->ageing != NULL) && !(set[SET_HEAT_WEAKENS] > 0.0 && self->heating != NULL))
		return FALSE;
	/* it is eaten from its edges as from its faces */
	if (box_of (self, &box))
		half = 0.5 * MIN (box.size[(box.k + 1) % 3], box.size[(box.k + 2) % 3]);
	if (set[SET_WEAKENS] > 0.0 && self->ageing != NULL)
	{
		stiffness = moment = 1.0;
		years_left (self, half, &stiffness, &moment);
		*out_stiffness *= pow (stiffness, set[SET_WEAKENS]);
		*out_moment *= pow (moment, set[SET_WEAKENS]);
	}
	if (set[SET_HEAT_WEAKENS] > 0.0 && self->heating != NULL)
	{
		stiffness = moment = 1.0;
		heat_left (self, half, &stiffness, &moment);
		*out_stiffness *= pow (stiffness, set[SET_HEAT_WEAKENS]);
		*out_moment *= pow (moment, set[SET_HEAT_WEAKENS]);
	}
	return TRUE;
}

void
_lrg_ageing_level_weigh (LrgAgeingComponent *self)
{
	LrgEntity3D  *entity = entity_of (self);
	LrgComponent *weight;
	const gdouble *set;
	gdouble       lost = 0.0, charred = 0.0;

	if (entity == NULL || self->settings == NULL)
		return;
	set = values_of (self);
	if (!(set[SET_WEAKENS] > 0.0 && self->ageing != NULL) && !(set[SET_HEAT_WEAKENS] > 0.0 && self->heating != NULL))
		return;
	weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);
	/* a condition3d says it itself */
	if (weight == NULL || condition_beside (self) != NULL)
		return;
	if (set[SET_WEAKENS] > 0.0 && self->ageing != NULL)
		lost += 0.5 * MAX (lrg_ageing_get_new_thickness (self->ageing) - lrg_ageing_get_thickness (self->ageing) - self->fire_took, 0.0);
	if (set[SET_HEAT_WEAKENS] > 0.0 && self->heating != NULL)
	{
		const gdouble there = lrg_heating_get_thickness (self->heating);
		const gdouble gone = MAX (_lrg_heating_get_lost (self->heating) - (there - lrg_heating_get_sound_thickness (self->heating)), 0.0);

		lost += 0.5 * gone;
		if (lrg_heating_get_char_depth (self->heating, 0) + lrg_heating_get_char_depth (self->heating, 1) > 0.0)
			charred = 0.5 * MAX (there - lrg_heating_get_sound_thickness (self->heating), 0.0);
	}
	/* a hundredth of a millimetre is not felt */
	if (fabs (lost - self->weighed[0]) < 1e-5 && fabs (charred - self->weighed[1]) < 1e-5)
		return;
	self->weighed[0] = lost;
	self->weighed[1] = charred;
	g_object_set (weight, "lost", ageing_within (lost, 0.0, 100.0), "charred", ageing_within (charred, 0.0, 100.0), NULL);
}

void
_lrg_ageing_level_leave (LrgAgeingComponent *self)
{
	LrgWorld3D *world;

	if (self->pool_seen != NULL)
	{
		world = lrg_entity3d_get_world (self->pool_seen);
		if (world != NULL)
			lrg_world3d_remove_entity (world, self->pool_seen);
		g_clear_object (&self->pool_seen);
	}
	g_clear_object (&self->pool);
	self->in_fire[0] = self->in_fire[1] = FALSE;
	self->fire_took = self->told[1] = 0.0;
	self->weighed[0] = self->weighed[1] = 0.0;
	self->cold_moment = NAN;
	self->melt = self->slag = 0;
	self->liquid_known = NULL;
	if (!self->listed)
		return;
	if (self->member_of != NULL)
	{
		Level *level = level_of (self->member_of, FALSE);

		if (level != NULL)
		{
			g_ptr_array_remove (level->members, self);
			/* the pairs know it by its address */
			g_array_set_size (level->pairs, 0);
			level->wait = 0.0;
		}
		g_clear_weak_pointer (&self->member_of);
	}
	self->listed = FALSE;
}
