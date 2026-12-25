/* lrg-raft-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRaftComponent and LrgRaftPartComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-raft-component.h"
#include "lrg-ocean-component-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-light-set.h"
#include "../graphics/lrg-water-surface.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"

#define NOBODY (G_MAXUINT)

/* ==========================================================================
 * LrgRaftPartComponent
 * ========================================================================== */

struct _LrgRaftPartComponent
{
	LrgComponent parent_instance;

	gchar       *kind;
	gfloat       size[3];
	gfloat       density;
};

G_DEFINE_FINAL_TYPE (LrgRaftPartComponent, lrg_raft_part_component, LRG_TYPE_COMPONENT)

enum
{
	PART_0,
	PART_KIND,
	PART_SIZE_X,
	PART_SIZE_Y,
	PART_SIZE_Z,
	PART_DENSITY,
	N_PART_PROPS
};

static GParamSpec *part_props[N_PART_PROPS];

/* kg/m3 with the air that is shut in: spruce, green logs, a drum of 200 l and
 * 20 kg, polystyrene */
static const struct
{
	const gchar *kind;
	gfloat       density;
	gboolean     round;
} kinds[] = { { "plank", 480.0f, FALSE }, { "log", 650.0f, TRUE }, { "barrel", 95.0f, TRUE }, { "foam", 30.0f, FALSE }, { "box", 500.0f, FALSE } };

static guint
kind_of (LrgRaftPartComponent *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
		if (g_strcmp0 (self->kind, kinds[i].kind) == 0)
			return i;
	return 0;
}

static gfloat
density_of (LrgRaftPartComponent *self)
{
	return self->density > 0.0f ? self->density : kinds[kind_of (self)].density;
}

static LrgPhysicsShape *
shape_of (LrgRaftPartComponent *self,
          gfloat               *out_turn)
{
	const gfloat *s = self->size;

	out_turn[0] = out_turn[1] = out_turn[2] = 0.0f;
	out_turn[3] = 1.0f;
	if (kinds[kind_of (self)].round)
	{
		/* a cylinder stands along y; this one lies along x */
		out_turn[2] = 0.70710678f;
		out_turn[3] = 0.70710678f;
		return lrg_physics_shape_new_cylinder (0.5f * s[1], 0.5f * s[0]);
	}
	return lrg_physics_shape_new_box (0.5f * s[0], 0.5f * s[1], 0.5f * s[2]);
}

static void
lrg_raft_part_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgRaftPartComponent *self = LRG_RAFT_PART_COMPONENT (object);

	switch (prop_id)
	{
	case PART_KIND: g_value_set_string (value, self->kind); break;
	case PART_SIZE_X:
	case PART_SIZE_Y:
	case PART_SIZE_Z: g_value_set_float (value, self->size[prop_id - PART_SIZE_X]); break;
	case PART_DENSITY: g_value_set_float (value, self->density); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_raft_part_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgRaftPartComponent *self = LRG_RAFT_PART_COMPONENT (object);

	switch (prop_id)
	{
	case PART_KIND:
		g_free (self->kind);
		self->kind = g_value_dup_string (value);
		if (self->kind == NULL || g_strcmp0 (self->kind, kinds[kind_of (self)].kind) != 0)
			g_warning ("LrgRaftPartComponent: there is no part '%s'; it is a plank", self->kind != NULL ? self->kind : "");
		break;
	case PART_SIZE_X:
	case PART_SIZE_Y:
	case PART_SIZE_Z: self->size[prop_id - PART_SIZE_X] = g_value_get_float (value); break;
	case PART_DENSITY: self->density = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_raft_part_component_finalize (GObject *object)
{
	g_free (LRG_RAFT_PART_COMPONENT (object)->kind);
	G_OBJECT_CLASS (lrg_raft_part_component_parent_class)->finalize (object);
}

static void
lrg_raft_part_component_class_init (LrgRaftPartComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_raft_part_component_finalize;
	object_class->get_property = lrg_raft_part_component_get_property;
	object_class->set_property = lrg_raft_part_component_set_property;

	/**
	 * LrgRaftPartComponent:kind:
	 *
	 * plank, log, barrel, foam or box: how heavy it is and whether it is round.
	 *
	 * Since: 0.36
	 */
	part_props[PART_KIND] = g_param_spec_string ("kind", NULL, "plank, log, barrel, foam or box", "plank", rw);

	/**
	 * LrgRaftPartComponent:size-x:
	 *
	 * Metres; the length of logs and barrels.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres", 0.01f, 100.0f, 1.0f, rw);

	/**
	 * LrgRaftPartComponent:size-y:
	 *
	 * Metres; how thick logs and barrels are.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres", 0.01f, 100.0f, 0.1f, rw);

	/**
	 * LrgRaftPartComponent:size-z:
	 *
	 * Metres.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres", 0.01f, 100.0f, 1.0f, rw);

	/**
	 * LrgRaftPartComponent:density:
	 *
	 * kg/m3 over all of its room; 0 for what its kind has.
	 *
	 * Since: 0.36
	 */
	part_props[PART_DENSITY] = g_param_spec_float ("density", NULL, "kg/m3, 0: of its kind", 0.0f, 25000.0f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_PART_PROPS, part_props);
}

static void
lrg_raft_part_component_init (LrgRaftPartComponent *self)
{
	self->kind = g_strdup ("plank");
	self->size[0] = self->size[2] = 1.0f;
	self->size[1] = 0.1f;
}

LrgRaftPartComponent *
lrg_raft_part_component_new (const gchar *kind,
                             gfloat       size_x,
                             gfloat       size_y,
                             gfloat       size_z)
{
	return g_object_new (LRG_TYPE_RAFT_PART_COMPONENT, "kind", kind != NULL ? kind : "plank", "size-x", CLAMP (size_x, 0.01f, 100.0f), "size-y",
	                     CLAMP (size_y, 0.01f, 100.0f), "size-z", CLAMP (size_z, 0.01f, 100.0f), NULL);
}

gfloat
lrg_raft_part_component_get_mass (LrgRaftPartComponent *self)
{
	gfloat                     turn[4];
	g_autoptr(LrgPhysicsShape) shape = NULL;

	g_return_val_if_fail (LRG_IS_RAFT_PART_COMPONENT (self), 0.0f);
	shape = shape_of (self, turn);
	return density_of (self) * lrg_physics_shape_get_volume (shape);
}

/* ==========================================================================
 * LrgRaftComponent
 * ========================================================================== */

struct _LrgRaftComponent
{
	LrgComponent       parent_instance;

	/* the properties */
	gfloat             well[3];
	gfloat             well_floor;
	gfloat             scuppers;
	gfloat             pump;
	gfloat             friction;

	LrgWorld3D        *home;          /* weak */
	LrgDynamicsWorld  *physics;
	LrgLiquidFloating *floats;
	LrgPhysicsShape   *shape;
	guint              body;
	GArray            *built;         /* RaftPlace: what it was built from */
	guint              turn;
	gfloat             mass;
	gfloat             center[3];
	gfloat             inertia[9];
	LrgDeckWater      *water;
	gboolean           water_changed;
	gfloat             weighed;       /* kg of water the body knows of */
	gfloat             middle[3];     /* and where */
	gfloat             before[3];     /* velocity */
	gfloat             speed[3];      /* of the next body: m/s, and rad/s */
	gfloat             spin[3];
	gfloat             now[16];
	LrgOceanComponent *keeps_dry;     /* weak: that was told of the well */
	LrgWaterSurface   *surface;
	gdouble            time;
	gchar             *save_id;
	gdouble            saved;         /* m3 to put in, below 0 none */
	OceanVoice         slaps;
	gfloat             lifted;        /* N, the step before */
	gfloat             quiet;         /* s since the last slap */
};

static void lrg_raft_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgRaftComponent, lrg_raft_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_raft_component_saveable_init))

enum
{
	PROP_0,
	PROP_WELL_LENGTH,
	PROP_WELL_HEIGHT,
	PROP_WELL_WIDTH,
	PROP_WELL_FLOOR,
	PROP_SCUPPERS,
	PROP_PUMP,
	PROP_FRICTION,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* The parts below an entity, not those of a raft that lies on this one. */
static void
find_below (LrgEntity3D *entity,
            GPtrArray   *out)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (entity);
	guint      i;

	for (i = 0; children != NULL && i < children->len; i++)
	{
		LrgEntity3D  *child = g_ptr_array_index (children, i);
		LrgComponent *part = LRG_COMPONENT (lrg_entity3d_get_component (child, LRG_TYPE_RAFT_PART_COMPONENT));

		if (lrg_entity3d_get_component (child, LRG_TYPE_RAFT_COMPONENT) != NULL)
			continue;
		if (part != NULL && lrg_component_get_enabled (part) && lrg_entity3d_is_active_in_hierarchy (child))
			g_ptr_array_add (out, part);
		find_below (child, out);
	}
}

/* All of a raft; it may be a part itself. */
static void
find_parts (LrgEntity3D *raft,
            GPtrArray   *out)
{
	LrgComponent *part = LRG_COMPONENT (lrg_entity3d_get_component (raft, LRG_TYPE_RAFT_PART_COMPONENT));

	if (part != NULL && lrg_component_get_enabled (part))
		g_ptr_array_add (out, part);
	find_below (raft, out);
}

/* Where a part is in the space of the raft. */
static void
place_of (LrgEntity3D          *raft,
          LrgRaftPartComponent *part,
          gfloat               *out_place,
          gfloat               *out_turn)
{
	gfloat a[4], b[4], inverse[4], p[3], q[3], d[3];
	guint  k;

	lrg_entity3d_get_world_rotation (raft, a);
	lrg_entity3d_get_world_position (raft, p);
	lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (part)), b);
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (part)), q);
	inverse[0] = -a[0];
	inverse[1] = -a[1];
	inverse[2] = -a[2];
	inverse[3] = a[3];
	for (k = 0; k < 3; k++)
		d[k] = q[k] - p[k];
	lrg_math3d_quat_rotate_vector (inverse, d, out_place);
	lrg_math3d_quat_multiply (inverse, b, out_turn);
}

/* What a part was when the raft was built. */
typedef struct
{
	guint  kind;
	gfloat size[3];
	gfloat density;
	gfloat place[3];
	gfloat turn[4];
} RaftPlace;

static void
look_at_parts (LrgEntity3D *raft,
               GPtrArray   *parts,
               GArray      *out)
{
	guint i;

	g_array_set_size (out, parts->len);
	for (i = 0; i < parts->len; i++)
	{
		LrgRaftPartComponent *part = g_ptr_array_index (parts, i);
		RaftPlace            *now = &g_array_index (out, RaftPlace, i);

		now->kind = kind_of (part);
		now->density = density_of (part);
		memcpy (now->size, part->size, sizeof now->size);
		place_of (raft, part, now->place, now->turn);
	}
}

/* Whether somebody has built on it.  Places come back through the turns of the
 * whole raft, and far from the origin less exactly: what that rounds is no
 * change, and all else adds up until it is one. */
static gboolean
is_built_so (LrgEntity3D *raft,
             GArray      *was,
             GArray      *now)
{
	gfloat p[3];
	gfloat most;
	guint  i, k;

	if (was->len != now->len)
		return FALSE;
	lrg_entity3d_get_world_position (raft, p);
	most = 0.005f + 1e-6f * (fabsf (p[0]) + fabsf (p[1]) + fabsf (p[2]));
	for (i = 0; i < now->len; i++)
	{
		const RaftPlace *a = &g_array_index (was, RaftPlace, i);
		const RaftPlace *b = &g_array_index (now, RaftPlace, i);
		const gfloat     dot = a->turn[0] * b->turn[0] + a->turn[1] * b->turn[1] + a->turn[2] * b->turn[2] + a->turn[3] * b->turn[3];

		if (a->kind != b->kind || a->density != b->density || memcmp (a->size, b->size, sizeof a->size) != 0)
			return FALSE;
		for (k = 0; k < 3; k++)
			if (!(fabsf (a->place[k] - b->place[k]) <= most))
				return FALSE;
		/* q and -q are the same turn */
		for (k = 0; k < 4; k++)
			if (!(fabsf (a->turn[k] - (dot < 0.0f ? -b->turn[k] : b->turn[k])) <= 0.0025f))
				return FALSE;
	}
	return TRUE;
}

/* Parts, their places and masses, as one shape.  Returns NULL without any. */
static LrgPhysicsShape *
build (LrgRaftComponent *self,
       LrgEntity3D      *entity,
       GPtrArray        *parts)
{
	g_autoptr(LrgPhysicsShape) whole = lrg_physics_shape_new_compound ();
	gdouble                    mass = 0.0;
	gdouble                    center[3] = { 0.0, 0.0, 0.0 };
	gdouble                    about[9] = { 0.0 };       /* the origin */
	guint                      i, a, b;

	for (i = 0; i < parts->len; i++)
	{
		LrgRaftPartComponent      *part = g_ptr_array_index (parts, i);
		g_autoptr(LrgPhysicsShape) shape = NULL;
		gfloat                     lie[4], turn[4], place[3], q[4];
		gfloat                     own, com[3], j[9];
		gdouble                    r[9], c[3];
		guint                      k, l;

		shape = shape_of (part, lie);
		place_of (entity, part, place, turn);
		lrg_math3d_quat_multiply (turn, lie, q);
		if (lrg_physics_shape_compound_add_child (whole, shape, place, q) < 0 ||
		    !lrg_physics_shape_get_mass_properties (shape, density_of (part), &own, com, j))
			continue;
		/* the tensor turned into the axes of the raft, column by column */
		for (a = 0; a < 3; a++)
		{
			gfloat unit[3] = { 0.0f, 0.0f, 0.0f };
			gfloat out[3];

			unit[a] = 1.0f;
			lrg_math3d_quat_rotate_vector (q, unit, out);
			for (k = 0; k < 3; k++)
				r[a * 3 + k] = out[k];
		}
		for (k = 0; k < 3; k++)
			c[k] = place[k] + r[k] * com[0] + r[3 + k] * com[1] + r[6 + k] * com[2];
		for (k = 0; k < 3; k++)
			for (l = 0; l < 3; l++)
			{
				gdouble sum = 0.0;

				for (a = 0; a < 3; a++)
					for (b = 0; b < 3; b++)
						sum += r[a * 3 + k] * j[a * 3 + b] * r[b * 3 + l];
				sum += own * ((k == l ? c[0] * c[0] + c[1] * c[1] + c[2] * c[2] : 0.0) - c[k] * c[l]);
				about[k * 3 + l] += sum;
			}
		mass += own;
		for (k = 0; k < 3; k++)
			center[k] += own * c[k];
	}
	if (!(mass > 0.0))
		return NULL;
	for (a = 0; a < 3; a++)
		center[a] /= mass;
	for (a = 0; a < 3; a++)
		for (b = 0; b < 3; b++)
			self->inertia[a * 3 + b] = (gfloat) (about[a * 3 + b] - mass * ((a == b ? center[0] * center[0] + center[1] * center[1] + center[2] * center[2] : 0.0) -
			                                                                center[a] * center[b]));
	self->mass = (gfloat) mass;
	for (a = 0; a < 3; a++)
		self->center[a] = (gfloat) center[a];
	return g_steal_pointer (&whole);
}

/* Tells the body what it weighs with the water that is in it. */
static void
weigh (LrgRaftComponent *self,
       gboolean          always)
{
	const gdouble volume = self->water != NULL ? lrg_deck_water_get_volume (self->water) : 0.0;
	const gfloat  extra = (gfloat) (volume * 1025.0);
	gfloat        middle[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        center[3];
	gfloat        j[9];
	gfloat        mass;
	guint         a, b;

	if (extra > 0.0f)
		(void) lrg_deck_water_get_center (self->water, middle);
	if (!always && fabsf (extra - self->weighed) < 0.002f * self->mass &&
	    extra * (fabsf (middle[0] - self->middle[0]) + fabsf (middle[1] - self->middle[1]) + fabsf (middle[2] - self->middle[2])) < 0.002f * self->mass)
		return;
	mass = self->mass + extra;
	for (a = 0; a < 3; a++)
		center[a] = (self->mass * self->center[a] + extra * middle[a]) / mass;
	memcpy (j, self->inertia, sizeof j);
	/* the water as a lump: what sloshes does not turn with the hull */
	{
		const gfloat *from[2] = { self->center, middle };
		const gfloat  m[2] = { self->mass, extra };
		guint         i;

		for (i = 0; i < 2; i++)
		{
			const gfloat d[3] = { from[i][0] - center[0], from[i][1] - center[1], from[i][2] - center[2] };

			for (a = 0; a < 3; a++)
				for (b = 0; b < 3; b++)
					j[a * 3 + b] += m[i] * ((a == b ? d[0] * d[0] + d[1] * d[1] + d[2] * d[2] : 0.0f) - d[a] * d[b]);
		}
	}
	if (lrg_dynamics_world_set_mass_properties (self->physics, self->body, mass, center, j, NULL))
	{
		self->weighed = extra;
		memcpy (self->middle, middle, sizeof middle);
	}
}

/* The sea is not in the well, below its rim. */
static gboolean
is_in_well (const gfloat *point,
            gpointer      user_data)
{
	LrgRaftComponent *self = user_data;
	const gfloat     *m = self->now;
	const gfloat      d[3] = { point[0] - m[12], point[1] - m[13], point[2] - m[14] };
	gfloat            p[3];
	guint             k;

	for (k = 0; k < 3; k++)
		p[k] = m[k * 4] * d[0] + m[k * 4 + 1] * d[1] + m[k * 4 + 2] * d[2];
	return fabsf (p[0]) < 0.5f * self->well[0] - 0.005f && fabsf (p[2]) < 0.5f * self->well[2] - 0.005f && p[1] > self->well_floor - 0.02f &&
	       p[1] < self->well_floor + self->well[1];
}

static void
forget_ocean (LrgRaftComponent *self)
{
	if (self->keeps_dry != NULL)
		_lrg_ocean_component_set_dry (self->keeps_dry, self, NULL, NULL);
	g_clear_weak_pointer (&self->keeps_dry);
}

static void
drop_body (LrgRaftComponent *self)
{
	forget_ocean (self);
	_lrg_ocean_voice_stop (&self->slaps);
	if (self->physics != NULL && self->body != NOBODY)
		lrg_dynamics_world_remove_body (self->physics, self->body, NULL);
	self->body = NOBODY;
	g_array_set_size (self->built, 0);
	self->turn = 0;
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
	g_clear_object (&self->physics);
	g_clear_object (&self->shape);
}

static void
ensure_water (LrgRaftComponent *self)
{
	if (self->water_changed)
	{
		const gdouble was = self->water != NULL ? lrg_deck_water_get_volume (self->water) : 0.0;

		g_clear_object (&self->water);
		if (self->well[0] > 0.0f && self->well[1] > 0.0f && self->well[2] > 0.0f)
		{
			const gfloat lo[3] = { -0.5f * self->well[0], self->well_floor, -0.5f * self->well[2] };
			const gfloat hi[3] = { 0.5f * self->well[0], self->well_floor + self->well[1], 0.5f * self->well[2] };

			self->water = lrg_deck_water_new (lo, hi);
			lrg_deck_water_add (self->water, was);
		}
		self->water_changed = FALSE;
	}
	if (self->water == NULL)
		return;
	lrg_deck_water_set_openings (self->water, self->scuppers, self->pump);
	if (self->saved >= 0.0)
	{
		lrg_deck_water_add (self->water, self->saved - lrg_deck_water_get_volume (self->water));
		self->saved = -1.0;
	}
}

static gboolean
ensure_body (LrgRaftComponent *self,
             LrgWorld3D       *world,
             LrgEntity3D      *entity)
{
	LrgDynamicsWorld   *physics = lrg_world3d_get_physics (world);
	LrgDynamicsBodyKind kind;

	if (self->physics != physics || self->home != world)
	{
		drop_body (self);
		g_set_weak_pointer (&self->home, world);
		g_set_object (&self->physics, physics);
	}
	if (physics == NULL)
		return FALSE;
	if (self->body != NOBODY && !lrg_dynamics_world_get_body_kind (physics, self->body, &kind, NULL))
	{
		self->body = NOBODY;
		g_array_set_size (self->built, 0);
	}
	ensure_water (self);
	/* somebody may build on it while it floats: look some times a second */
	if (self->turn++ % 15u == 0 || self->body == NOBODY)
	{
		g_autoptr(GPtrArray) parts = g_ptr_array_new ();
		g_autoptr(GArray)    now = g_array_new (FALSE, FALSE, sizeof (RaftPlace));

		find_parts (entity, parts);
		look_at_parts (entity, parts, now);
		if (self->body == NOBODY || !is_built_so (entity, self->built, now))
		{
			g_autoptr(LrgPhysicsShape) shape = build (self, entity, parts);

			if (shape == NULL)
			{
				drop_body (self);
				return FALSE;
			}
			if (self->body != NOBODY && !lrg_dynamics_world_set_shape (physics, self->body, shape, NULL))
				return FALSE;
			if (self->body == NOBODY)
			{
				gfloat p[3], q[4];

				lrg_entity3d_get_world_position (entity, p);
				lrg_entity3d_get_world_rotation (entity, q);
				if (!lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, self->mass, p, q, &self->body, NULL))
				{
					self->body = NOBODY;
					return FALSE;
				}
				if (self->floats == NULL)
					self->floats = _lrg_liquid_floating_join (physics);
				lrg_dynamics_world_set_linear_velocity (physics, self->body, self->speed, NULL);
				lrg_dynamics_world_set_angular_velocity (physics, self->body, self->spin, NULL);
				memcpy (self->before, self->speed, sizeof self->before);
				memset (self->speed, 0, sizeof self->speed);
				memset (self->spin, 0, sizeof self->spin);
			}
			g_set_object (&self->shape, shape);
			lrg_dynamics_world_set_body_material (physics, self->body, self->friction, 0.05f, NULL);
			g_array_unref (self->built);
			self->built = g_steal_pointer (&now);
			weigh (self, TRUE);
		}
	}
	return self->body != NOBODY;
}

/* The water beside the raft, whatever it is made of. */
static gfloat
water_beside (const gfloat *point,
              gfloat       *out_velocity,
              gpointer      user_data)
{
	LrgRaftComponent *self = user_data;
	LrgLiquidSample   s;

	if (!_lrg_buoyancy_sample (self->floats->buoyancy, point, &s))
		return -G_MAXFLOAT;
	memcpy (out_velocity, s.velocity, sizeof s.velocity);
	return s.surface;
}

/* Water that comes over the side is seen, and a hull that is hit is heard. */
static void
show_blows (LrgRaftComponent *self,
            LrgWorld3D       *world,
            const gfloat     *velocity,
            gfloat            step)
{
	LrgBuoyancyState s;
	const gfloat    *m = self->now;
	guint            k;

	self->quiet += step;
	if (_lrg_ocean_voice_play (&self->slaps, world, &m[12], 0.0f, 31u) && lrg_buoyancy_get_state (self->floats->buoyancy, self->body, &s))
	{
		/* a wave gives its push at once: what the lift grows by in a step, over a
		 * twentieth of the weight */
		const gfloat more = s.lift[1] + s.slam[1] - self->lifted;
		const gfloat over = more - 0.05f * self->mass * 9.81f;

		if (over > 0.0f && self->quiet > 0.25f)
		{
			lrg_ocean_sound_slap (self->slaps.sound, 0.1f * over, 2.0f);
			self->quiet = 0.0f;
		}
		self->lifted = s.lift[1] + s.slam[1];
	}
	if (self->water != NULL)
	{
		gfloat       at[3];
		gfloat       p[3];
		const gfloat q = lrg_deck_water_get_inflow (self->water, at);

		if (q > 0.01f)
		{
			gfloat v[3];

			for (k = 0; k < 3; k++)
			{
				p[k] = m[k] * at[0] + m[4 + k] * at[1] + m[8 + k] * at[2] + m[12 + k];
				/* inwards, and up */
				v[k] = velocity[k] - 0.8f * (m[k] * at[0] + m[8 + k] * at[2]) / MAX (hypotf (at[0], at[2]), 0.1f);
			}
			v[1] += 1.2f;
			_lrg_ocean_component_spray (world, FALSE, p, 0.5f, v, 1.0f, (guint) MIN (q * step * 4000.0f, 60.0f));
			if (self->slaps.sound != NULL && self->quiet > 0.25f)
			{
				lrg_ocean_sound_slap (self->slaps.sound, 200.0f * q, 1.0f);
				self->quiet = 0.0f;
			}
		}
	}
}

static void
lrg_raft_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	LrgWorld3D       *world = lrg_component_get_world3d (component);
	gfloat            q[4];
	gfloat            v[3];

	if (entity == NULL || world == NULL || !(step > 0.0f) || !isfinite (step) || !ensure_body (self, world, entity))
		return;
	self->time += step;
	if (!lrg_dynamics_world_get_transform (self->physics, self->body, self->now, NULL))
		return;
	(void) lrg_dynamics_world_get_orientation (self->physics, self->body, q, NULL);
	(void) lrg_dynamics_world_get_linear_velocity (self->physics, self->body, v, NULL);
	lrg_entity3d_set_world_position (entity, &self->now[12]);
	lrg_entity3d_set_world_rotation (entity, q);
	if (self->water != NULL)
	{
		LrgOceanComponent *ocean = lrg_ocean_component_find (world);
		gfloat             a[3];
		guint              k;

		if (ocean != self->keeps_dry)
		{
			forget_ocean (self);
			g_set_weak_pointer (&self->keeps_dry, ocean);
			if (ocean != NULL)
				_lrg_ocean_component_set_dry (ocean, self, is_in_well, self);
		}
		for (k = 0; k < 3; k++)
			a[k] = (v[k] - self->before[k]) / step;
		lrg_deck_water_advance (self->water, self->now, v, a, 9.81f, water_beside, self, step);
		weigh (self, FALSE);
		{
			/* what the sides keep out carries */
			const gfloat *m = self->now;
			gfloat        at[3];
			gfloat        p[3];
			const gfloat  lift[3] = { 0.0f, (gfloat) (lrg_deck_water_get_kept_out (self->water, at) * 1025.0 * 9.81), 0.0f };

			if (lift[1] > 0.0f)
			{
				for (k = 0; k < 3; k++)
					p[k] = m[k] * at[0] + m[4 + k] * at[1] + m[8 + k] * at[2] + m[12 + k];
				lrg_dynamics_world_apply_force_at_point (self->physics, self->body, lift, p, NULL);
			}
		}
	}
	else
	{
		forget_ocean (self);
		/* no well any more: what was in it weighs nothing */
		if (self->weighed > 0.0f)
			weigh (self, TRUE);
	}
	show_blows (self, world, v, step);
	memcpy (self->before, v, sizeof v);
}

static void
lrg_raft_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	(void) world;
	drop_body (LRG_RAFT_COMPONENT (component));
}

static void
on_enabled (LrgRaftComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		drop_body (self);
}

/* ==========================================================================
 * The water in it, drawn
 * ========================================================================== */

#define NET (12)

typedef struct
{
	LrgRaftComponent *self;
	gfloat            eye[3];
} RaftDraw;

static void
raft_draw_free (gpointer data)
{
	RaftDraw *d = data;

	g_object_unref (d->self);
	g_free (d);
}

static void
draw_water (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	RaftDraw              *d = item->user_data;
	LrgRaftComponent      *self = d->self;
	LrgWorld3DRenderer    *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet           *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	g_autoptr(LrgLightSet) previous = NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || self->surface == NULL)
		return;
	if (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer))
	{
		lrg_water_surface_draw_depth (self->surface, (gfloat) fmod (self->time, 1000.0));
		return;
	}
	rlDrawRenderBatchActive ();
	if (renderer != NULL)
	{
		gfloat   sun[3];
		GrlColor glint = { 255, 242, 217, 255 };

		lrg_world3d_renderer_get_sun_direction (renderer, sun);
		lrg_water_surface_set_sun (self->surface, sun, &glint);
	}
	lrg_water_surface_capture_scene (self->surface);
	if (lrg_light_set_get_bound () != NULL)
		previous = g_object_ref (lrg_light_set_get_bound ());
	if (lights != NULL)
		lrg_light_set_bind (lights);
	lrg_water_surface_draw (self->surface, d->eye, (gfloat) fmod (self->time, 1000.0));
	rlDrawRenderBatchActive ();
	if (previous != NULL)
		lrg_light_set_bind (previous);
	else
		lrg_light_set_unbind ();
}

static void
lrg_raft_component_collect_render (LrgComponent  *component,
                                   LrgRenderList *list)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	const gfloat     *m = self->now;
	gfloat            points[NET * NET * 3];
	gfloat            slopes[NET * NET * 2];
	guint32           indices[(NET - 1) * (NET - 1) * 6];
	guint             n = 0;
	guint             x, z, k;
	LrgRenderItem     item;
	LrgBoundingBox3D  local;
	RaftDraw         *d;

	if (entity == NULL || self->water == NULL || self->body == NOBODY || lrg_deck_water_get_volume (self->water) < 1e-3 * self->well[0] * self->well[2])
		return;
	if (self->surface == NULL)
	{
		const GrlColor sea = { 26, 60, 70, 255 };
		const GrlColor foam = { 235, 240, 242, 255 };

		self->surface = lrg_water_surface_new ();
		lrg_water_surface_set_wave_count (self->surface, 0);
		lrg_water_surface_set_colors (self->surface, &sea, &sea, &foam);
		lrg_water_surface_set_absorption (self->surface, 0.6f, 0.15f, 0.1f);
		lrg_water_surface_set_environment_reflection (self->surface, 1.0f);
		lrg_water_surface_set_ripples (self->surface, 0.15f, 1.0f, 0.3f);
	}
	for (z = 0; z < NET; z++)
		for (x = 0; x < NET; x++)
		{
			const gfloat u = ((gfloat) x / (NET - 1) - 0.5f) * self->well[0] * 0.995f;
			const gfloat w = ((gfloat) z / (NET - 1) - 0.5f) * self->well[2] * 0.995f;
			const gfloat y = MIN (lrg_deck_water_get_level (self->water, u, w), self->well_floor + self->well[1]) + 0.003f;
			gfloat      *p = &points[(z * NET + x) * 3];

			for (k = 0; k < 3; k++)
				p[k] = m[k] * u + m[4 + k] * y + m[8 + k] * w + m[12 + k];
			slopes[(z * NET + x) * 2] = slopes[(z * NET + x) * 2 + 1] = 0.0f;
		}
	for (z = 0; z + 1 < NET; z++)
		for (x = 0; x + 1 < NET; x++)
		{
			const guint32 a = z * NET + x;
			const gfloat  u = (((gfloat) x + 0.5f) / (NET - 1) - 0.5f) * self->well[0];
			const gfloat  w = (((gfloat) z + 0.5f) / (NET - 1) - 0.5f) * self->well[2];

			if (lrg_deck_water_get_level (self->water, u, w) < self->well_floor + 0.002f)
				continue;
			indices[n++] = a;
			indices[n++] = a + NET;
			indices[n++] = a + NET + 1;
			indices[n++] = a;
			indices[n++] = a + NET + 1;
			indices[n++] = a + 1;
		}
	if (n == 0)
		return;
	/* what the whole plane tilts */
	{
		const gfloat *a = points, *b = &points[(NET - 1) * 3], *c = &points[(NET - 1) * NET * 3];
		const gfloat  e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		const gfloat  f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		const gfloat  ny = f[2] * e[0] - f[0] * e[2];
		const gfloat  nx = f[1] * e[2] - f[2] * e[1];
		const gfloat  nz = f[0] * e[1] - f[1] * e[0];

		if (fabsf (ny) > 1e-4f)
			for (k = 0; k < NET * NET; k++)
			{
				slopes[k * 2] = CLAMP (-nx / ny, -2.0f, 2.0f);
				slopes[k * 2 + 1] = CLAMP (-nz / ny, -2.0f, 2.0f);
			}
	}
	lrg_water_surface_set_moving_mesh (self->surface, points, NET * NET * 3, slopes, NULL, indices, n);
	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	{
		const gfloat r = 0.6f * hypotf (hypotf (self->well[0], self->well[2]), self->well[1]) + fabsf (self->well_floor);

		local.min.x = m[12] - r;
		local.min.y = m[13] - r;
		local.min.z = m[14] - r;
		local.max.x = m[12] + r;
		local.max.y = m[13] + r;
		local.max.z = m[14] + r;
	}
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x202u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (RaftDraw, 1);
	d->self = g_object_ref (self);
	lrg_render_list_get_eye (list, d->eye);
	item.draw_func = draw_water;
	item.user_data = d;
	item.user_data_destroy = raft_draw_free;
	lrg_render_list_add (list, &item);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_raft_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WELL_LENGTH: g_value_set_float (value, self->well[0]); break;
	case PROP_WELL_HEIGHT: g_value_set_float (value, self->well[1]); break;
	case PROP_WELL_WIDTH: g_value_set_float (value, self->well[2]); break;
	case PROP_WELL_FLOOR: g_value_set_float (value, self->well_floor); break;
	case PROP_SCUPPERS: g_value_set_float (value, self->scuppers); break;
	case PROP_PUMP: g_value_set_float (value, self->pump); break;
	case PROP_FRICTION: g_value_set_float (value, self->friction); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_raft_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WELL_LENGTH: self->well[0] = g_value_get_float (value); break;
	case PROP_WELL_HEIGHT: self->well[1] = g_value_get_float (value); break;
	case PROP_WELL_WIDTH: self->well[2] = g_value_get_float (value); break;
	case PROP_WELL_FLOOR: self->well_floor = g_value_get_float (value); break;
	case PROP_SCUPPERS: self->scuppers = g_value_get_float (value); break;
	case PROP_PUMP: self->pump = g_value_get_float (value); break;
	case PROP_FRICTION:
		self->friction = g_value_get_float (value);
		if (self->body != NOBODY)
			lrg_dynamics_world_set_body_material (self->physics, self->body, self->friction, 0.05f, NULL);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_WELL_LENGTH || prop_id == PROP_WELL_HEIGHT || prop_id == PROP_WELL_WIDTH || prop_id == PROP_WELL_FLOOR)
		self->water_changed = TRUE;
}

static void
lrg_raft_component_dispose (GObject *object)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (object);

	drop_body (self);
	g_clear_weak_pointer (&self->home);
	g_clear_object (&self->water);
	g_clear_object (&self->surface);
	G_OBJECT_CLASS (lrg_raft_component_parent_class)->dispose (object);
}

static void
lrg_raft_component_finalize (GObject *object)
{
	g_free (LRG_RAFT_COMPONENT (object)->save_id);
	g_array_unref (LRG_RAFT_COMPONENT (object)->built);
	G_OBJECT_CLASS (lrg_raft_component_parent_class)->finalize (object);
}

static void
lrg_raft_component_class_init (LrgRaftComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_raft_component_dispose;
	object_class->finalize = lrg_raft_component_finalize;
	object_class->get_property = lrg_raft_component_get_property;
	object_class->set_property = lrg_raft_component_set_property;
	component_class->fixed_update = lrg_raft_component_fixed_update;
	component_class->collect_render = lrg_raft_component_collect_render;
	component_class->world_exited = lrg_raft_component_world_exited;

	/**
	 * LrgRaftComponent:well-length:
	 *
	 * The room between the sides that holds water, along x, metres; 0 for a raft
	 * that water runs off.
	 *
	 * Since: 0.36
	 */
	props[PROP_WELL_LENGTH] = g_param_spec_float ("well-length", NULL, "Metres along x; 0: water runs off", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:well-height:
	 *
	 * How high the sides are above the floor, metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_WELL_HEIGHT] = g_param_spec_float ("well-height", NULL, "Metres from floor to rim", 0.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:well-width:
	 *
	 * The room between the sides along z, metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_WELL_WIDTH] = g_param_spec_float ("well-width", NULL, "Metres along z", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:well-floor:
	 *
	 * Height of the floor in the space of the raft, metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_WELL_FLOOR] = g_param_spec_float ("well-floor", NULL, "Height of the floor in the raft", -50.0f, 50.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:scuppers:
	 *
	 * m2 of holes at the floor: drains, gaps, a leak.
	 *
	 * Since: 0.36
	 */
	props[PROP_SCUPPERS] = g_param_spec_float ("scuppers", NULL, "m2 of holes at the floor", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:pump:
	 *
	 * m3/s that are pumped or bailed out.
	 *
	 * Since: 0.36
	 */
	props[PROP_PUMP] = g_param_spec_float ("pump", NULL, "m3/s pumped or bailed out", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgRaftComponent:friction:
	 *
	 * How well things stand on it.
	 *
	 * Since: 0.36
	 */
	props[PROP_FRICTION] = g_param_spec_float ("friction", NULL, "Of what stands on it", 0.0f, 10.0f, 0.7f, rw);

	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_raft_component_init (LrgRaftComponent *self)
{
	self->friction = 0.7f;
	self->body = NOBODY;
	self->saved = -1.0;
	self->built = g_array_new (FALSE, FALSE, sizeof (RaftPlace));
	self->now[0] = self->now[5] = self->now[10] = self->now[15] = 1.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgRaftComponent *
lrg_raft_component_new (void)
{
	return g_object_new (LRG_TYPE_RAFT_COMPONENT, NULL);
}

guint
lrg_raft_component_get_body_id (LrgRaftComponent *self)
{
	g_return_val_if_fail (LRG_IS_RAFT_COMPONENT (self), G_MAXUINT);
	return self->body;
}

/* Reads the parts for whoever asks before there is a body. */
static LrgPhysicsShape *
get_shape (LrgRaftComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(GPtrArray) parts = NULL;

	if (self->shape != NULL)
		return g_object_ref (self->shape);
	if (entity == NULL)
		return NULL;
	parts = g_ptr_array_new ();
	find_parts (entity, parts);
	return build (self, entity, parts);
}

gfloat
lrg_raft_component_get_mass (LrgRaftComponent *self)
{
	g_autoptr(LrgPhysicsShape) shape = NULL;

	g_return_val_if_fail (LRG_IS_RAFT_COMPONENT (self), 0.0f);
	shape = get_shape (self);
	return shape != NULL ? self->mass : 0.0f;
}

LrgDeckWater *
lrg_raft_component_get_water (LrgRaftComponent *self)
{
	g_return_val_if_fail (LRG_IS_RAFT_COMPONENT (self), NULL);
	ensure_water (self);
	return self->water;
}

gboolean
lrg_raft_component_measure (LrgRaftComponent *self,
                            gfloat            load,
                            gfloat            density,
                            gfloat           *out_draft,
                            gfloat           *out_freeboard,
                            gfloat           *out_stiffness)
{
	g_autoptr(LrgPhysicsShape) shape = NULL;
	LrgLiquidSubmerged         s;
	gfloat                     lo[3], hi[3];
	gfloat                     a, b;
	gfloat                     need;
	guint                      i;

	g_return_val_if_fail (LRG_IS_RAFT_COMPONENT (self), FALSE);
	if (out_draft != NULL)
		*out_draft = 0.0f;
	if (out_freeboard != NULL)
		*out_freeboard = 0.0f;
	if (out_stiffness != NULL)
		*out_stiffness = 0.0f;
	shape = get_shape (self);
	if (shape == NULL || !(density > 0.0f) || !isfinite (density) || !isfinite (load))
		return FALSE;
	need = (self->mass + MAX (load, 0.0f)) / density;
	lrg_physics_shape_get_local_bounds (shape, lo, hi);
	if (!lrg_liquid_submerge_shape (shape, NULL, hi[1] + 1.0f, &s) || s.volume <= need)
		return FALSE;
	a = lo[1];
	b = hi[1];
	for (i = 0; i < 30; i++)
	{
		const gfloat y = 0.5f * (a + b);

		(void) lrg_liquid_submerge_shape (shape, NULL, y, &s);
		if (s.volume > need)
			b = y;
		else
			a = y;
	}
	if (out_draft != NULL)
		*out_draft = b - lo[1];
	if (out_freeboard != NULL)
		*out_freeboard = hi[1] - b;
	if (out_stiffness != NULL)
	{
		/* leaned by two degrees about the longer side: how far aside does the
		 * lift go? */
		const gfloat angle = 0.035f;
		const guint  axis = hi[0] - lo[0] >= hi[2] - lo[2] ? 0 : 2;
		const gfloat c = cosf (angle), n = sinf (angle);
		const gfloat heavy = (self->mass * self->center[1] + MAX (load, 0.0f) * hi[1]) / (self->mass + MAX (load, 0.0f));
		gfloat       m[16];
		gfloat       side;
		gfloat       weight;

		lrg_math3d_identity (m);
		if (axis == 0)
		{
			m[5] = c;
			m[6] = n;
			m[9] = -n;
			m[10] = c;
		}
		else
		{
			m[0] = c;
			m[1] = n;
			m[4] = -n;
			m[5] = c;
		}
		a = lo[1] - 1.0f;
		b = hi[1] + 1.0f;
		for (i = 0; i < 30; i++)
		{
			const gfloat y = 0.5f * (a + b);

			(void) lrg_liquid_submerge_shape (shape, m, y, &s);
			if (s.volume > need)
				b = y;
			else
				a = y;
		}
		/* where the weight and the lift are, sideways */
		weight = axis == 0 ? m[6] * heavy + m[10] * self->center[2] : m[0] * self->center[0] + m[4] * heavy;
		side = (axis == 0 ? s.center[2] : s.center[0]) - weight;
		/* it rights itself when the lift goes to the side that went down */
		*out_stiffness = (axis == 0 ? side : -side) / n;
	}
	return TRUE;
}

void
lrg_raft_component_push (LrgRaftComponent *self,
                         const gfloat     *point,
                         const gfloat     *force)
{
	const gfloat *m;
	gfloat        at[3];
	guint         k;

	g_return_if_fail (LRG_IS_RAFT_COMPONENT (self));
	g_return_if_fail (point != NULL && force != NULL);
	if (self->body == NOBODY || !isfinite (force[0]) || !isfinite (force[1]) || !isfinite (force[2]))
		return;
	m = self->now;
	for (k = 0; k < 3; k++)
		at[k] = m[k] * point[0] + m[4 + k] * point[1] + m[8 + k] * point[2] + m[12 + k];
	lrg_dynamics_world_apply_force_at_point (self->physics, self->body, force, at, NULL);
}

/* ==========================================================================
 * LrgSaveable: the water that is in it, and how it moves
 * ========================================================================== */

static const gchar *
lrg_raft_component_get_save_id (LrgSaveable *saveable)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (saveable);
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "raft";
	g_free (self->save_id);
	self->save_id = g_strconcat ("raft-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_raft_component_save (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (saveable);
	gchar             number[G_ASCII_DTOSTR_BUF_SIZE];
	gfloat            speed[3];
	gfloat            spin[3];

	(void) error;
	lrg_save_context_write_string (context, "water",
	                               g_ascii_dtostr (number, sizeof number, self->saved >= 0.0      ? self->saved
	                                                                      : self->water != NULL ? lrg_deck_water_get_volume (self->water)
	                                                                                            : 0.0));
	memcpy (speed, self->speed, sizeof speed);
	memcpy (spin, self->spin, sizeof spin);
	if (self->body != NOBODY)
	{
		(void) lrg_dynamics_world_get_linear_velocity (self->physics, self->body, speed, NULL);
		(void) lrg_dynamics_world_get_angular_velocity (self->physics, self->body, spin, NULL);
	}
	_lrg_ocean_write_speed (context, "speed", speed);
	_lrg_ocean_write_speed (context, "spin", spin);
	return TRUE;
}

static gboolean
lrg_raft_component_load (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgRaftComponent *self = LRG_RAFT_COMPONENT (saveable);
	const gchar      *text = lrg_save_context_read_string (context, "water", NULL);

	(void) error;
	if (text != NULL)
	{
		const gdouble v = g_ascii_strtod (text, NULL);

		self->saved = isfinite (v) ? CLAMP (v, 0.0, 1e6) : 0.0;
		/* it stands where the entity is */
		drop_body (self);
		_lrg_ocean_read_speed (context, "speed", self->speed);
		_lrg_ocean_read_speed (context, "spin", self->spin);
	}
	return TRUE;
}

static void
lrg_raft_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_raft_component_get_save_id;
	iface->save = lrg_raft_component_save;
	iface->load = lrg_raft_component_load;
}
