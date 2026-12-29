/* lrg-rope-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRopeComponent: ropes of a level, and what they lie on.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../physics/lrg-collide.h"
#include "../physics/lrg-rope-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-rope-component.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-private.h"

#define HOLDS (0.5f)     /* friction where one of the two does not say what it is made of; chosen */

struct _LrgRopeComponent
{
	LrgComponent     parent_instance;

	gchar           *material;
	gchar           *guid;
	gfloat           from[3], to[3];
	gfloat           length;
	gfloat           radius;
	gfloat           damping;
	gfloat           friction;
	guint            segments;
	gboolean         collides;

	LrgWorld3D      *world;
	MakeBodies       bodies;         /* of its target */
	LrgSoftWorld    *joined;         /* nullable: that knows it now */
	LrgRope         *rope;
	LrgStuff        *stuff;
	LrgPhysicsShape *probe;
	MakeSwitch       power;
	gdouble          seen;           /* what it was drawn as */
	SoftLump         warmth;         /* what it rubs off, all through it alike */
	LrgSubstance    *beside;         /* not owned, to compare: what it touched last, and how that holds */
	gfloat           holds;
	gchar           *past;
	gfloat           ends[2][3];     /* where they were in the last step */
	gboolean         away;           /* its past is of one that was put away, and they were there: */
	gfloat           left[2][3];
	gchar           *save_id;
};

static void lrg_rope_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgRopeComponent, lrg_rope_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_rope_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_TARGET_GUID,
	PROP_SEGMENTS,
	PROP_COLLIDES,
	PROP_TENSION,
	PROP_TEMPERATURE,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_LENGTH,
	PROP_RADIUS,
	PROP_DAMPING,
	PROP_FRICTION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
write_past (LrgRopeComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (self->rope == NULL)
		return;
	buffer = lrg_state_buffer_new ();
	lrg_state_buffer_write_float (buffer, lrg_rope_get_length (self->rope));
	_lrg_rope_save_state (self->rope, buffer);
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
	self->away = TRUE;
	memcpy (self->left, self->ends, sizeof self->left);
}

static void
put_away (LrgRopeComponent *self)
{
	if (self->rope != NULL && self->joined != NULL)
		(void) lrg_soft_world_remove_rope (self->joined, self->rope);
	g_clear_object (&self->joined);
	g_clear_object (&self->rope);
	g_clear_object (&self->probe);
	g_clear_pointer (&self->stuff, lrg_stuff_free);
	_lrg_soft_lump_clear (&self->warmth);
	self->seen = NAN;
}

/* where its two ends are in the world; FALSE while its target is missing */
static gboolean
find_ends (LrgRopeComponent *self,
           gfloat            ends[2][3])
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	lrg_entity3d_transform_point (entity, self->from, ends[0]);
	if (self->guid == NULL || *self->guid == '\0')
	{
		memcpy (ends[1], self->to, sizeof ends[1]);
		return TRUE;
	}
	if (self->bodies.target == NULL)
	{
		self->bodies.target = lrg_world3d_find_by_guid (self->world, self->guid);
		if (self->bodies.target == NULL)
			return FALSE;
		g_object_add_weak_pointer (G_OBJECT (self->bodies.target), (gpointer *) &self->bodies.target);
	}
	lrg_entity3d_transform_point (self->bodies.target, self->to, ends[1]);
	return TRUE;
}

static void
make_rope (LrgRopeComponent *self,
           gfloat            ends[2][3])
{
	gfloat length = self->length, kept = 0.0f;
	g_autoptr(LrgStateBuffer) buffer = self->past != NULL ? _lrg_make_from_text (self->past) : NULL;

	if (length <= 0.0f)
	{
		length = 1.05f * sqrtf ((ends[1][0] - ends[0][0]) * (ends[1][0] - ends[0][0]) + (ends[1][1] - ends[0][1]) * (ends[1][1] - ends[0][1]) +
		                        (ends[1][2] - ends[0][2]) * (ends[1][2] - ends[0][2]));
		/* one that was saved was made where its ends were otherwise apart */
		if (buffer != NULL && lrg_state_buffer_get_remaining (buffer) >= sizeof kept)
			kept = lrg_state_buffer_read_float (buffer);
		if (isfinite (kept) && kept > 0.0f)
			length = kept;
	}
	else if (buffer != NULL && lrg_state_buffer_get_remaining (buffer) >= sizeof kept)
		(void) lrg_state_buffer_read_float (buffer);
	self->rope = lrg_rope_new (self->segments, MAX (length, 0.01f));
	self->stuff = _lrg_soft_level_find_stuff (LRG_COMPONENT (self), NULL, self->material, "hemp-rope", 1.0);
	self->probe = lrg_physics_shape_new_sphere (self->radius);
	lrg_rope_set_iterations (self->rope, 24);
	if (buffer != NULL && !_lrg_rope_load_state (self->rope, buffer))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a rope was saved otherwise than it is described now: it is new");
	else if (buffer != NULL && self->away)
	{
		/* somebody put its ends elsewhere while it was not there: it went along */
		gfloat by[2][3];
		guint  i, k;

		for (i = 0; i < 2; i++)
			for (k = 0; k < 3; k++)
				by[i][k] = ends[i][k] - self->left[i][k];
		_lrg_rope_carry (self->rope, by[0], by[1]);
	}
	self->away = FALSE;
	g_clear_pointer (&self->past, g_free);
	self->seen = NAN;
}

/* how the rope holds on to a body: by what both are made of, unless somebody said */
static gfloat
find_holds (LrgRopeComponent *self,
            guint             body)
{
	LrgSubstanceLibrary        *library;
	LrgEntity3D                *entity;
	LrgSubstance               *mine = NULL, *its;
	g_autoptr(LrgMadeOf)        made = NULL, own = NULL;
	g_autoptr(LrgSubstancePair) pair = NULL;
	gdouble                     friction;

	if (self->friction >= 0.0f)
		return self->friction;
	entity = lrg_world3d_find_body_entity (self->world, body);
	made = entity != NULL ? lrg_made_of_find (entity) : NULL;
	its = made != NULL ? lrg_made_of_get_outside (made) : NULL;
	if (its == NULL)
		return HOLDS;
	if (its == self->beside)
		return self->holds;
	library = lrg_substance_library_get_default ();
	if (self->material != NULL && *self->material != '\0')
		mine = lrg_substance_library_get (library, self->material, NULL);
	if (mine == NULL)
	{
		own = lrg_made_of_find (lrg_component_get_entity (LRG_COMPONENT (self)));
		mine = own != NULL ? lrg_made_of_get_outside (own) : NULL;
	}
	if (mine == NULL)
		mine = lrg_substance_library_get (library, "hemp-rope", NULL);
	pair = mine != NULL ? lrg_substance_library_get_pair (library, mine, its) : NULL;
	friction = pair != NULL ? lrg_substance_pair_get_friction_at_rest (pair, 0.0, NAN) : NAN;
	self->beside = its;
	self->holds = isfinite (friction) && friction >= 0.0 ? (gfloat) MIN (friction, 10.0) : HOLDS;
	return self->holds;
}

/* What of the bodies it lies on: a plane for each of its points, as of cloth. */
static void
lie_on_bodies (LrgRopeComponent *self,
               LrgDynamicsWorld *physics,
               gfloat            step)
{
	g_autoptr(GArray) found = NULL;
	g_autoptr(GArray) touches = NULL;
	const gfloat     *p;
	guint             n, i, k, b, own[2];
	gfloat            low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	/* farther than it falls in a step from a table's height */
	const gfloat      margin = self->radius + 6.0f * step;

	p = lrg_rope_get_points (self->rope, &n);
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], p[3 * i + k] - margin);
			high[k] = MAX (high[k], p[3 * i + k] + margin);
		}
	found = lrg_dynamics_world_overlap_aabb (physics, low, high, G_MAXUINT32);
	if (found == NULL || found->len == 0)
		return;
	(void) _lrg_soft_level_find_holder (LRG_COMPONENT (self), &own[0]);
	own[1] = self->bodies.target != NULL ? _lrg_make_body_of (self->bodies.target) : LRG_PHYSICS_NO_BODY;
	touches = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
	for (i = 1; i + 1 < n; i++)
	{
		gfloat best = -G_MAXFLOAT, plane[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, at[16];
		guint    whose = LRG_PHYSICS_NO_BODY;
		gboolean several = FALSE;
		guint  m, q;

		lrg_math3d_identity (at);
		memcpy (at + 12, p + 3 * i, 3 * sizeof *at);
		for (b = 0; b < found->len; b++)
		{
			const guint      body = g_array_index (found, guint, b);
			LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, body);
			gfloat           there[16];

			if (body == own[0] || body == own[1] || shape == NULL || lrg_dynamics_world_get_sensor (physics, body) ||
			    !lrg_dynamics_world_get_transform (physics, body, there, NULL))
				continue;
			g_array_set_size (touches, 0);
			if (lrg_collide_shapes_all (shape, there, self->probe, at, margin, touches) == 0)
				continue;
			for (m = 0; m < touches->len; m++)
			{
				const LrgContactManifold *touch = &g_array_index (touches, LrgContactManifold, m);

				for (q = 0; q < touch->n_points; q++)
				{
					gfloat own[4];

					memcpy (own, touch->normal, 3 * sizeof *own);
					own[3] = own[0] * p[3 * i] + own[1] * p[3 * i + 1] + own[2] * p[3 * i + 2] + touch->depths[q];
					several = _lrg_rope_set_point_ground (self->rope, i, own, find_holds (self, body)) || several;
				}
				for (q = 0; q < touch->n_points; q++)
					if (touch->depths[q] > best)
					{
						best = touch->depths[q];
						whose = body;
						memcpy (plane, touch->normal, 3 * sizeof *plane);
						plane[3] = plane[0] * p[3 * i] + plane[1] * p[3 * i + 1] + plane[2] * p[3 * i + 2] + best;
					}
			}
		}
		/* one that does not rest has room for one, and what is soft there was asked already */
		if (best > -G_MAXFLOAT && !several && !_lrg_rope_has_plane (self->rope, i))
			(void) lrg_rope_set_point_plane (self->rope, i, plane, best > 0.0f ? MIN (find_holds (self, whose), 1.0f) : 0.0f);
	}
}

static void
lrg_rope_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgRopeComponent *self = LRG_ROPE_COMPONENT (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	LrgDynamicsWorld *physics;
	gfloat            ends[2][3];

	if (self->world == NULL || entity == NULL)
		return;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (entity), "soft") && !self->power.on && self->rope != NULL)
	{
		write_past (self);
		put_away (self);
	}
	if (!self->power.on)
		return;
	if (!_lrg_soft_level_is_there (component) || !find_ends (self, ends))
	{
		write_past (self);
		put_away (self);
		return;
	}
	if (self->rope == NULL)
		make_rope (self, ends);
	if (self->joined == NULL)
	{
		const gdouble density = lrg_stuff_ask_or (self->stuff, "density", 900.0);

		self->joined = g_object_ref (lrg_soft_world_get_for_level (self->world));
		lrg_soft_world_add_rope (self->joined, self->rope, density * G_PI * self->radius * self->radius, self->radius);
	}
	/* a rope of a level is there with the part "soft" alone */
	lrg_rope_set_keeps_speed (self->rope, TRUE);
	lrg_rope_set_rests (self->rope, TRUE);
	lrg_rope_set_damping (self->rope, self->damping);
	lrg_rope_set_anchors (self->rope, ends[0], ends[1]);
	memcpy (self->ends, ends, sizeof self->ends);
	physics = lrg_world3d_get_physics (self->world);
	if (self->collides && physics != NULL)
		lie_on_bodies (self, physics, step);
	lrg_rope_step (self->rope, step);
	{
		const gdouble mass = lrg_stuff_ask_or (self->stuff, "density", 900.0) * G_PI * self->radius * self->radius * lrg_rope_get_length (self->rope);

		_lrg_soft_lump_follow (&self->warmth, G_OBJECT (entity), mass * lrg_stuff_ask_or (self->stuff, "heat-capacity", 1500.0),
		                       2.0 * G_PI * self->radius * lrg_rope_get_length (self->rope), mass * lrg_rope_get_rubbed (self->rope), step);
	}
}

static void
lrg_rope_component_late_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgRopeComponent       *self = LRG_ROPE_COMPONENT (component);
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgComponent           *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	g_autoptr(LrgSoftRods)  rods = NULL;
	LrgMeshData            *mesh;
	const gfloat           *p, *m;
	gdouble                 mark = 0.0;
	guint                   n, i, body;

	(void) delta;
	/* a body draws itself; a rope needs an entity of its own */
	if (renderer == NULL || self->rope == NULL || _lrg_soft_level_find_holder (component, &body) == entity)
		return;
	p = lrg_rope_get_points (self->rope, &n);
	m = lrg_entity3d_peek_world_matrix (entity);
	for (i = 0; i < 3 * n; i++)
		mark += p[i] * (1.0 + 0.37 * (i % 7u));
	for (i = 0; i < 16; i++)
		mark += m[i] * (1.0 + 0.61 * i);
	if (fabs (mark - self->seen) < 1e-5)
		return;
	self->seen = mark;
	rods = lrg_soft_rods_new (self->stuff);
	(void) lrg_soft_rods_add (rods, p, n, &self->radius, 1);
	mesh = _lrg_soft_level_draw (rods, entity, FALSE, 1.0);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

static void
lrg_rope_component_world_entered (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LRG_ROPE_COMPONENT (component)->world = world;
}

static void
lrg_rope_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgRopeComponent *self = LRG_ROPE_COMPONENT (component);

	(void) world;
	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	self->world = NULL;
}

/* ==== saving ==== */

static const gchar *
lrg_rope_component_get_save_id (LrgSaveable *saveable)
{
	LrgRopeComponent *self = (LrgRopeComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "rope", &self->save_id);
}

static gboolean
lrg_rope_component_save (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgRopeComponent *self = (LrgRopeComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->rope != NULL)
		g_clear_pointer (&self->past, g_free);
	return TRUE;
}

static gboolean
lrg_rope_component_load (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgRopeComponent *self = (LrgRopeComponent *) saveable;
	g_autofree gchar *past = g_strdup (lrg_save_context_read_string (context, "past", NULL));

	(void) error;
	/* what is not made yet waits for that */
	lrg_rope_component_reset (self);
	self->past = g_steal_pointer (&past);
	/* a save says where it was, wherever its entity is */
	self->away = FALSE;
	return TRUE;
}

static void
lrg_rope_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_rope_component_get_save_id;
	iface->save = lrg_rope_component_save;
	iface->load = lrg_rope_component_load;
}

/* ==== the object ==== */

LrgRopeComponent *
lrg_rope_component_new (void)
{
	return g_object_new (LRG_TYPE_ROPE_COMPONENT, NULL);
}

LrgRope *
lrg_rope_component_get_rope (LrgRopeComponent *self)
{
	g_return_val_if_fail (LRG_IS_ROPE_COMPONENT (self), NULL);
	return self->rope;
}

void
lrg_rope_component_reset (LrgRopeComponent *self)
{
	g_return_if_fail (LRG_IS_ROPE_COMPONENT (self));
	put_away (self);
	g_clear_pointer (&self->past, g_free);
}

static void
lrg_rope_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgRopeComponent *self = LRG_ROPE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->guid); break;
	case PROP_SEGMENTS: g_value_set_uint (value, self->segments); break;
	case PROP_COLLIDES: g_value_set_boolean (value, self->collides); break;
	case PROP_TEMPERATURE: g_value_set_float (value, (gfloat) _lrg_soft_lump_get_temperature (&self->warmth)); break;
	case PROP_TENSION: g_value_set_float (value, self->rope != NULL ? lrg_rope_get_tension (self->rope) : 0.0f); break;
	case PROP_FROM_X: g_value_set_float (value, self->from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->to[2]); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_DAMPING: g_value_set_float (value, self->damping); break;
	case PROP_FRICTION: g_value_set_float (value, self->friction); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_rope_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgRopeComponent *self = LRG_ROPE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	/* its ends, how it slides and slows: the same rope goes on */
	case PROP_FROM_X: self->from[0] = g_value_get_float (value); return;
	case PROP_FROM_Y: self->from[1] = g_value_get_float (value); return;
	case PROP_FROM_Z: self->from[2] = g_value_get_float (value); return;
	case PROP_TO_X: self->to[0] = g_value_get_float (value); return;
	case PROP_TO_Y: self->to[1] = g_value_get_float (value); return;
	case PROP_TO_Z: self->to[2] = g_value_get_float (value); return;
	case PROP_DAMPING: self->damping = g_value_get_float (value); return;
	case PROP_FRICTION: self->friction = g_value_get_float (value); return;
	case PROP_COLLIDES: self->collides = g_value_get_boolean (value); return;
	case PROP_TARGET_GUID: g_free (self->guid); self->guid = g_value_dup_string (value); _lrg_make_forget_target (&self->bodies); return;
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); self->beside = NULL; break;
	case PROP_SEGMENTS: self->segments = g_value_get_uint (value); break;
	case PROP_LENGTH: self->length = g_value_get_float (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another one: made in the next step */
	lrg_rope_component_reset (self);
}

static void
lrg_rope_component_finalize (GObject *object)
{
	LrgRopeComponent *self = LRG_ROPE_COMPONENT (object);

	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	g_free (self->material);
	g_free (self->guid);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_rope_component_parent_class)->finalize (object);
}

static void
lrg_rope_component_class_init (LrgRopeComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_rope_component_finalize;
	object_class->get_property = lrg_rope_component_get_property;
	object_class->set_property = lrg_rope_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_rope_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_rope_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_rope_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_rope_component_late_update;

	/**
	 * LrgRopeComponent:material:
	 *
	 * What it is made of, by name (lrg_stuff_find()); empty for what its entity says it is made
	 * of, or else hemp.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgRopeComponent:target-guid:
	 *
	 * The entity that holds its end; empty for the level itself.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The entity at its end", NULL, flags);

	/**
	 * LrgRopeComponent:segments:
	 *
	 * How finely it is cut.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SEGMENTS] = g_param_spec_uint ("segments", NULL, "Pieces", 2, LRG_ROPE_MAX_SEGMENTS, 24, flags);

	/**
	 * LrgRopeComponent:collides:
	 *
	 * Whether it lies on bodies; on what is soft it does so in any case.
	 *
	 * Since: 0.45
	 */
	properties[PROP_COLLIDES] = g_param_spec_boolean ("collides", NULL, "Lies on bodies", TRUE, flags);

	/**
	 * LrgRopeComponent:tension:
	 *
	 * How far its ends are apart by its length: 1 when it is taut.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TENSION] = g_param_spec_float ("tension", NULL, "1: it is taut", 0.0f, 1.0f, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgRopeComponent:temperature:
	 *
	 * K, warmer than the air by what it rubbed off, where the setting `from-losses` of the
	 * part "heat" has it so.  All through it alike.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K", 0.0f, G_MAXFLOAT, 293.15f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgRopeComponent:from-x:
	 *
	 * Its start in the space of its entity, x in metres.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its start, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRopeComponent:from-y:
	 *
	 * Its start, y.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its start, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRopeComponent:from-z:
	 *
	 * Its start, z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its start, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRopeComponent:to-x:
	 *
	 * Its end in the space of the target, or of the level, x in metres.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "Its end, x", -G_MAXFLOAT, G_MAXFLOAT, 1.0f, flags);

	/**
	 * LrgRopeComponent:to-y:
	 *
	 * Its end, y.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "Its end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRopeComponent:to-z:
	 *
	 * Its end, z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "Its end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRopeComponent:length:
	 *
	 * Metres; 0: a twentieth more than its ends are apart when it is made.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "Metres, 0: a little more than its ends are apart", 0.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgRopeComponent:radius:
	 *
	 * Metres: half of its thickness.
	 *
	 * Since: 0.45
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "Half its thickness, m", 0.0001f, 1.0f, 0.008f, flags);

	/**
	 * LrgRopeComponent:damping:
	 *
	 * Share of its speed that is left after a second.
	 *
	 * Since: 0.45
	 */
	properties[PROP_DAMPING] = g_param_spec_float ("damping", NULL, "Speed kept in a second", 0.0f, 1.0f, 0.2f, flags);

	/**
	 * LrgRopeComponent:friction:
	 *
	 * How it holds on to bodies: a coefficient of friction.  Below 0: that of the two
	 * materials, and 0.5 where one of them is not known.  On what is soft it has that of the
	 * #LrgSoftWorld.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FRICTION] = g_param_spec_float ("friction", NULL, "Friction on bodies; below 0: by materials", -1.0f, 10.0f, -1.0f, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_rope_component_init (LrgRopeComponent *self)
{
	self->to[0] = 1.0f;
	self->radius = 0.008f;
	self->damping = 0.2f;
	self->friction = -1.0f;
	self->segments = 24;
	self->collides = TRUE;
	self->seen = NAN;
}
