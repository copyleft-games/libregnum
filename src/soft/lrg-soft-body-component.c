/* lrg-soft-body-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBodyComponent: soft bodies in a level.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-soft-body-component.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-private.h"

#define HELD_BY 0u

struct _LrgSoftBodyComponent
{
	LrgComponent  parent_instance;

	gchar        *material;
	gchar        *shape;
	gfloat        size[3];
	gfloat        cell;
	gfloat        skin, pressure, leak;
	gchar        *held;
	gboolean      itself;
	gboolean      tears;
	guint         shapes;           /* of the mesh that is drawn */

	MakeBodies    bodies;
	LrgStuff     *stuff;            /* said by lrg_soft_body_component_set_stuff() */
	LrgSoftBody  *body;
	LrgMeshData  *mesh;             /* that is drawn; its corners are those of the body */
	LrgMeshData  *first;            /* the mesh of the renderer before it was dented */
	MakeSwitch    power;
	guint         tick;
	gfloat        place[16];        /* where this put its entity */
	gdouble       lay[3];           /* where it came to rest last */
	guint         rests;            /* how often it did elsewhere */
	gboolean      refused;          /* the mesh is none that it can be: said once */
	gboolean      drawn;            /* as it is now */
	gchar        *past;
	gboolean      away;             /* that is of one that was put away, and it was there: */
	gfloat        left[16];
	gchar        *save_id;
};

static void lrg_soft_body_component_saveable_init (LrgSaveableInterface *iface);
static void read_past (LrgSoftBodyComponent *self);
static void write_past (LrgSoftBodyComponent *self);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSoftBodyComponent, lrg_soft_body_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_soft_body_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_SHAPE,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_SKIN,
	PROP_PRESSURE,
	PROP_LEAK,
	PROP_HELD,
	PROP_TOUCHES_ITSELF,
	PROP_DENT,
	PROP_GAS,
	PROP_TEARS,
	PROP_TORN,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static gboolean
is_held (LrgSoftBodyComponent *self)
{
	return g_strcmp0 (self->held, "bottom") == 0 || g_strcmp0 (self->held, "top") == 0 || g_strcmp0 (self->held, "all") == 0;
}

static void
put_away (LrgSoftBodyComponent *self)
{
	if (self->body != NULL && self->bodies.world != NULL)
		(void) lrg_soft_world_remove (lrg_soft_world_get_for_level (self->bodies.world), LRG_SOFT_THING (self->body));
	g_clear_object (&self->body);
	g_clear_pointer (&self->mesh, lrg_mesh_data_free);
	self->drawn = FALSE;
	self->refused = FALSE;
}

/* The corners its entity holds. */
static void
hold (LrgSoftBodyComponent *self)
{
	gfloat  low[3], high[3];
	gdouble cell;

	if (!is_held (self) || !lrg_soft_thing_get_bounds (LRG_SOFT_THING (self->body), low, high))
		return;
	(void) lrg_soft_body_get_cage (self->body, &cell);
	low[0] -= (gfloat) cell;
	low[1] -= (gfloat) cell;
	low[2] -= (gfloat) cell;
	high[0] += (gfloat) cell;
	high[1] += (gfloat) cell;
	high[2] += (gfloat) cell;
	/* its lowest or highest corners, and none of those a cube further */
	if (g_strcmp0 (self->held, "bottom") == 0)
		high[1] = low[1] + (gfloat) (1.5 * cell);
	else if (g_strcmp0 (self->held, "top") == 0)
		low[1] = high[1] - (gfloat) (1.5 * cell);
	(void) lrg_soft_body_hold (self->body, low, high, HELD_BY);
}

static LrgSoftBody *
make_of_mesh (LrgSoftBodyComponent *self,
              const LrgStuff       *stuff)
{
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent       *renderer = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	g_autoptr(GError)   error = NULL;
	g_autofree gfloat  *scaled = NULL;
	const gfloat       *points;
	const guint32      *indices;
	LrgSoftBody        *body;
	gfloat              scale[3];
	gsize               n_floats = 0;
	gsize               n_indices = 0;
	gsize               i;

	if (self->first == NULL && renderer != NULL && lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer)) != NULL)
		self->first = lrg_mesh_data_copy (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer)));
	points = self->first != NULL ? lrg_mesh_data_get_positions (self->first, &n_floats) : NULL;
	indices = self->first != NULL ? lrg_mesh_data_get_indices (self->first, &n_indices) : NULL;
	if (points == NULL || indices == NULL)
		return NULL;
	lrg_entity3d_get_world_scale (entity, scale);
	scaled = g_new (gfloat, n_floats);
	for (i = 0; i < n_floats; i++)
		scaled[i] = points[i] * scale[i % 3u];
	body = lrg_soft_body_new (stuff, scaled, (guint) n_floats, indices, (guint) n_indices, self->cell, &error);
	if (body == NULL && !self->refused)
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "the mesh of \"%s\" cannot be a soft body: %s", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "", error->message);
		self->refused = TRUE;
	}
	return body;
}

static void
make_body (LrgSoftBodyComponent *self)
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgStuff)  stuff = _lrg_soft_level_find_stuff (LRG_COMPONENT (self), self->stuff, self->material, "soft-rubber", self->power.factor);
	const gfloat         half[3] = { 0.5f * self->size[0], 0.5f * self->size[1], 0.5f * self->size[2] };

	if (g_strcmp0 (self->shape, "mesh") == 0)
	{
		if (self->refused)
			return;
		self->body = make_of_mesh (self, stuff);
	}
	else if (g_strcmp0 (self->shape, "ball") == 0)
		self->body = lrg_soft_body_new_ball (stuff, half[0], self->cell);
	else
		self->body = lrg_soft_body_new_box (stuff, half, self->cell);
	if (self->body == NULL)
		return;
	if (self->skin > 0.0f && !lrg_soft_body_set_gas (self->body, self->skin, self->pressure, self->leak))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a soft body cannot have a skin of %g m: it is solid", self->skin);
	lrg_soft_body_set_tearing (self->body, self->tears ? MAX (lrg_substance_part_get_setting (G_OBJECT (entity), "soft", "tearing"), 0.0) : 0.0);
	_lrg_soft_level_get_matrix (entity, self->place);
	lrg_soft_body_place (self->body, self->place);
	lrg_soft_body_set_frame (self->body, HELD_BY, self->place);
	hold (self);
	lrg_soft_thing_set_touches (LRG_SOFT_THING (self->body), TRUE, self->itself);
	_lrg_soft_level_add (self->bodies.world, LRG_SOFT_THING (self->body), LRG_COMPONENT (self), self->material, "soft-rubber");
	self->lay[0] = self->place[12];
	self->lay[1] = self->place[13];
	self->lay[2] = self->place[14];
	self->tick = 0;
	read_past (self);
}

/* Its entity goes where it is. */
static void
follow (LrgSoftBodyComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       at[3], turn[4], scale[3], place[16];

	self->drawn = FALSE;
	if (is_held (self))
		return;
	lrg_soft_body_get_place (self->body, place);
	lrg_math3d_decompose_quat (place, at, turn, scale);
	lrg_entity3d_set_world_position (entity, at);
	lrg_entity3d_set_world_rotation (entity, turn);
	/* as it says it itself, with its rounding: nobody else moved it */
	_lrg_soft_level_get_matrix (entity, self->place);
}

/* ==== what others are told, and what is saved ==== */

static gboolean
write_state (LrgComponent   *component,
             LrgStateBuffer *buffer)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);

	if (self->body == NULL)
		return FALSE;
	lrg_soft_thing_save_state (LRG_SOFT_THING (self->body), buffer);
	return TRUE;
}

static gboolean
read_state (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);

	if (self->body == NULL || !lrg_soft_thing_load_state (LRG_SOFT_THING (self->body), buffer, NULL))
		return FALSE;
	follow (self);
	return TRUE;
}

/* m of all channels in it */
static gdouble
find_torn (LrgSoftBodyComponent *self)
{
	gdouble all = 0.0, length;
	guint   i;

	for (i = 0; self->body != NULL && lrg_soft_body_get_channel (self->body, i, &length, NULL, NULL); i++)
		all += length;
	return all;
}

/* where it came to rest, how far it is dented, and how deep something went in */
static gdouble
get_mark (LrgComponent *component)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);

	return self->body != NULL ? self->rests + lrg_soft_body_get_dent (self->body) + find_torn (self) : 0.0;
}

const SoftTold *
_lrg_soft_body_component_told (void)
{
	static const SoftTold told = { get_mark, write_state, read_state };

	return &told;
}

/* ==== the level ==== */

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (client);

	(void) old_physics;
	write_past (self);
	put_away (self);
	self->bodies.physics = new_physics;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (client);
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat                place[16];
	gfloat                off = 0.0f;
	guint                 k;

	(void) dt;
	self->bodies.physics = physics;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (entity), "soft") && self->body != NULL)
	{
		write_past (self);
		put_away (self);
	}
	if (!self->power.on)
		return;
	if (!_lrg_soft_level_is_there (LRG_COMPONENT (self)))
	{
		if (self->body != NULL)
			write_past (self);
		put_away (self);
		return;
	}
	if (self->body == NULL)
		make_body (self);
	if (self->body == NULL)
		return;
	/* what goes into it the host decides */
	self->body->guest = _lrg_soft_level_is_guest (self->bodies.world);
	_lrg_soft_level_get_matrix (entity, place);
	for (k = 0; k < 16; k++)
		off = MAX (off, fabsf (place[k] - self->place[k]));
	if (is_held (self))
		lrg_soft_body_set_frame (self->body, HELD_BY, place);
	else if (off > 1e-3f)
		/* somebody put it elsewhere */
		lrg_soft_body_place (self->body, place);
	if (off > 1e-3f)
		memcpy (self->place, place, sizeof place);
	_lrg_soft_level_refresh (self->bodies.world, LRG_SOFT_THING (self->body), LRG_COMPONENT (self), self->tick++);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (client);

	(void) physics;
	(void) dt;
	if (self->body == NULL)
		return;
	if (lrg_soft_thing_is_asleep (LRG_SOFT_THING (self->body)))
	{
		const gdouble way[3] = { self->place[12] - self->lay[0], self->place[13] - self->lay[1], self->place[14] - self->lay[2] };

		if (make_length (way) > 0.01)
		{
			self->rests++;
			self->lay[0] = self->place[12];
			self->lay[1] = self->place[13];
			self->lay[2] = self->place[14];
		}
		return;
	}
	follow (self);
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_soft_body_component_late_update (LrgComponent *component,
                                     gfloat        delta)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);
	LrgEntity3D          *entity = lrg_component_get_entity (component);
	LrgComponent         *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	const gfloat         *points;
	const gfloat         *normals;
	gfloat               *to[2];
	gfloat                into[16];
	guint                 n, i, k;

	(void) delta;
	if (renderer == NULL || self->body == NULL || self->drawn)
		return;
	self->drawn = TRUE;
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (self->body), &n);
	normals = lrg_soft_body_get_normals (self->body, NULL);
	if (points == NULL || normals == NULL)
		return;
	if (self->shapes != self->body->shapes)
		g_clear_pointer (&self->mesh, lrg_mesh_data_free);
	self->shapes = self->body->shapes;
	if (self->mesh == NULL)
	{
		guint          n_indices;
		const guint32 *faces = lrg_soft_body_get_triangles (self->body, &n_indices);

		/* that of the renderer keeps what else it has: where its texture lies, its slots */
		if (self->first != NULL && g_strcmp0 (self->shape, "mesh") == 0 && 3u * lrg_mesh_data_get_n_vertices (self->first) == n)
			self->mesh = lrg_mesh_data_copy (self->first);
		else
		{
			self->mesh = lrg_mesh_data_new ();
			(void) lrg_mesh_data_set_positions (self->mesh, points, n);
			(void) lrg_mesh_data_set_indices (self->mesh, faces, n_indices);
		}
		(void) lrg_mesh_data_set_normals (self->mesh, normals, n);
	}
	lrg_entity3d_get_world_matrix (entity, into);
	if (!lrg_math3d_invert (into, into))
		return;
	to[0] = lrg_mesh_data_edit_positions (self->mesh);
	to[1] = lrg_mesh_data_edit_normals (self->mesh);
	for (i = 0; i < n; i += 3)
	{
		gfloat size;

		lrg_math3d_transform_point (into, points + i, to[0] + i);
		lrg_math3d_transform_direction (into, normals + i, to[1] + i);
		size = MAX (sqrtf (to[1][i] * to[1][i] + to[1][i + 1u] * to[1][i + 1u] + to[1][i + 2u] * to[1][i + 2u]), 1e-9f);
		for (k = 0; k < 3; k++)
			to[1][i + k] /= size;
	}
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), self->mesh);
}

LrgSoftBody *
lrg_soft_body_component_get_body (LrgSoftBodyComponent *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY_COMPONENT (self), NULL);
	return self->body;
}

/* ==== saving ==== */

static void
write_past (LrgSoftBodyComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (!write_state (LRG_COMPONENT (self), buffer))
		return;
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
	self->away = TRUE;
	memcpy (self->left, self->place, sizeof self->left);
}

static void
read_past (LrgSoftBodyComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	const gboolean            away = self->away;
	gfloat                    place[16];
	gfloat                    off = 0.0f;
	guint                     k;

	if (self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	g_clear_pointer (&self->past, g_free);
	self->away = FALSE;
	/* where its entity is by now */
	memcpy (place, self->place, sizeof place);
	if (!read_state (LRG_COMPONENT (self), buffer))
	{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a softbody was saved otherwise than it is described now: it is new");
		return;
	}
	for (k = 0; away && k < 16; k++)
		off = MAX (off, fabsf (place[k] - self->left[k]));
	if (off <= 1e-3f)
		return;
	/* somebody put it elsewhere while it was not there: as if it had been */
	if (!is_held (self))
	{
		gfloat at[3], turn[4], scale[3];

		lrg_math3d_decompose_quat (place, at, turn, scale);
		lrg_entity3d_set_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), at);
		lrg_entity3d_set_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), turn);
	}
	memcpy (self->place, place, sizeof place);
	_lrg_soft_body_put (self->body, HELD_BY, place);
}

static const gchar *
lrg_soft_body_component_get_save_id (LrgSaveable *saveable)
{
	LrgSoftBodyComponent *self = (LrgSoftBodyComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "softbody", &self->save_id);
}

static gboolean
lrg_soft_body_component_save (LrgSaveable     *saveable,
                              LrgSaveContext  *context,
                              GError         **error)
{
	LrgSoftBodyComponent *self = (LrgSoftBodyComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->body != NULL)
		g_clear_pointer (&self->past, g_free);
	return TRUE;
}

static gboolean
lrg_soft_body_component_load (LrgSaveable     *saveable,
                              LrgSaveContext  *context,
                              GError         **error)
{
	LrgSoftBodyComponent *self = (LrgSoftBodyComponent *) saveable;
	g_autofree gchar *past = g_strdup (lrg_save_context_read_string (context, "past", NULL));

	(void) error;
	/* as new, and then as it was; what is not made yet waits for that */
	lrg_soft_body_component_repair (self);
	self->past = g_steal_pointer (&past);
	/* a save says where it was, wherever its entity is */
	self->away = FALSE;
	return TRUE;
}

static void
lrg_soft_body_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_soft_body_component_get_save_id;
	iface->save = lrg_soft_body_component_save;
	iface->load = lrg_soft_body_component_load;
}

/* ==== the object ==== */

static void
lrg_soft_body_component_world_entered (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);

	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_soft_body_component_world_exited (LrgComponent *component,
                                LrgWorld3D   *world)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (component);

	put_away (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
}

LrgSoftBodyComponent *
lrg_soft_body_component_new (void)
{
	return g_object_new (LRG_TYPE_SOFT_BODY_COMPONENT, NULL);
}

void
lrg_soft_body_component_set_stuff (LrgSoftBodyComponent *self,
                                   const LrgStuff *stuff)
{
	g_return_if_fail (LRG_IS_SOFT_BODY_COMPONENT (self));
	lrg_stuff_free (self->stuff);
	self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : NULL;
	lrg_soft_body_component_repair (self);
}

void
lrg_soft_body_component_repair (LrgSoftBodyComponent *self)
{
	g_return_if_fail (LRG_IS_SOFT_BODY_COMPONENT (self));
	put_away (self);
	g_clear_pointer (&self->past, g_free);
}

static void
lrg_soft_body_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_SHAPE: g_value_set_string (value, self->shape); break;
	case PROP_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y: g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z: g_value_set_float (value, self->size[2]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_SKIN: g_value_set_float (value, self->skin); break;
	case PROP_PRESSURE: g_value_set_float (value, self->pressure); break;
	case PROP_LEAK: g_value_set_float (value, self->leak); break;
	case PROP_HELD: g_value_set_string (value, self->held); break;
	case PROP_TOUCHES_ITSELF: g_value_set_boolean (value, self->itself); break;
	case PROP_DENT: g_value_set_float (value, self->body != NULL ? (gfloat) lrg_soft_body_get_dent (self->body) : 0.0f); break;
	case PROP_TEARS: g_value_set_boolean (value, self->tears); break;
	case PROP_TORN: g_value_set_float (value, (gfloat) find_torn (self)); break;
	case PROP_GAS: g_value_set_float (value, self->body != NULL ? (gfloat) lrg_soft_body_get_pressure (self->body) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_soft_body_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); break;
	case PROP_SHAPE: g_free (self->shape); self->shape = g_value_dup_string (value); break;
	case PROP_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y: self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z: self->size[2] = g_value_get_float (value); break;
	case PROP_CELL: self->cell = g_value_get_float (value); break;
	case PROP_SKIN: self->skin = g_value_get_float (value); break;
	case PROP_PRESSURE: self->pressure = g_value_get_float (value); break;
	case PROP_LEAK: self->leak = g_value_get_float (value); break;
	case PROP_HELD: g_free (self->held); self->held = g_value_dup_string (value); break;
	case PROP_TOUCHES_ITSELF: self->itself = g_value_get_boolean (value); break;
	case PROP_TEARS: self->tears = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another one: made in the next step */
	lrg_soft_body_component_repair (self);
}

static void
lrg_soft_body_component_finalize (GObject *object)
{
	LrgSoftBodyComponent *self = LRG_SOFT_BODY_COMPONENT (object);

	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	lrg_stuff_free (self->stuff);
	g_free (self->material);
	g_free (self->shape);
	g_free (self->held);
	g_clear_pointer (&self->first, lrg_mesh_data_free);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_soft_body_component_parent_class)->finalize (object);
}

static void
lrg_soft_body_component_class_init (LrgSoftBodyComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_soft_body_component_finalize;
	object_class->get_property = lrg_soft_body_component_get_property;
	object_class->set_property = lrg_soft_body_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_soft_body_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_soft_body_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_soft_body_component_late_update;

	/**
	 * LrgSoftBodyComponent:material:
	 *
	 * What it is made of, by name (lrg_stuff_find()); empty for what its entity says it is made
	 * of, or else soft rubber.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgSoftBodyComponent:shape:
	 *
	 * `box`, `ball` or `mesh`: the closed mesh of the renderer of its entity.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SHAPE] = g_param_spec_string ("shape", NULL, "box, ball or mesh", "box", flags);

	/**
	 * LrgSoftBodyComponent:size-x:
	 *
	 * Metres along x: of a box; a ball is as wide as this.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x", 0.001f, 1000.0f, 0.4f, flags);

	/**
	 * LrgSoftBodyComponent:size-y:
	 *
	 * Metres along y.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres along y", 0.001f, 1000.0f, 0.4f, flags);

	/**
	 * LrgSoftBodyComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.001f, 1000.0f, 0.4f, flags);

	/**
	 * LrgSoftBodyComponent:cell:
	 *
	 * Metres: the edge of the cubes it is worked out with; 0: a sixth of its longest side.  Half
	 * as large costs some sixteen times as much.
	 *
	 * Since: 0.45
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cube, m; 0: by its size", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgSoftBodyComponent:skin:
	 *
	 * Metres: how thick its skin is, when there is gas in it; 0: it is solid.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SKIN] = g_param_spec_float ("skin", NULL, "Thickness of its skin, m; 0: solid", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgSoftBodyComponent:pressure:
	 *
	 * Pascals of the gas in it above the air outside, at first.
	 *
	 * Since: 0.45
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pascals in it", 0.0f, 1e9f, 0.0f, flags);

	/**
	 * LrgSoftBodyComponent:leak:
	 *
	 * What of that pressure is lost in a second.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LEAK] = g_param_spec_float ("leak", NULL, "Share lost in a second", 0.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgSoftBodyComponent:held:
	 *
	 * Which side its entity holds: `none`, `bottom`, `top` or `all`.  What is held goes with its
	 * entity, and does not move it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HELD] = g_param_spec_string ("held", NULL, "What holds it", "none", flags);

	/**
	 * LrgSoftBodyComponent:touches-itself:
	 *
	 * Whether its sides touch each other.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TOUCHES_ITSELF] = g_param_spec_boolean ("touches-itself", NULL, "Touches itself", FALSE, flags);

	/**
	 * LrgSoftBodyComponent:dent:
	 *
	 * The largest strain that stayed in it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_DENT] = g_param_spec_float ("dent", NULL, "Strain that stayed", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgSoftBodyComponent:gas:
	 *
	 * Pascals in it now, above the air outside.
	 *
	 * Since: 0.45
	 */
	properties[PROP_GAS] = g_param_spec_float ("gas", NULL, "Pascals in it now", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgSoftBodyComponent:tears:
	 *
	 * Whether a ball that is heavy or fast enough goes into it, by what its material bears:
	 * lrg_soft_body_set_tearing().  Off unless it is said.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TEARS] = g_param_spec_boolean ("tears", NULL, "Balls may go into it", FALSE, flags);

	/**
	 * LrgSoftBodyComponent:torn:
	 *
	 * Metres of all channels that balls left in it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TORN] = g_param_spec_float ("torn", NULL, "Metres of channels in it", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_soft_body_component_init (LrgSoftBodyComponent *self)
{
	self->shape = g_strdup ("box");
	self->held = g_strdup ("none");
	self->size[0] = self->size[1] = self->size[2] = 0.4f;
}
