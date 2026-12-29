/* lrg-rod-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRodComponent: rods between things of a level.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-rod-component.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-private.h"

struct _LrgRodComponent
{
	LrgComponent  parent_instance;

	gchar        *material;
	gchar        *guid;
	gfloat        from[3], to[3];
	gchar        *start, *end;
	gfloat        radius, end_radius;
	gfloat        flat;
	gboolean      boxed;
	gfloat        turn;
	guint         segments;
	guint         strands;
	gfloat        spread, fan;
	gfloat        curl, curl_turns;
	gfloat        bending;
	gboolean      collides, itself;

	MakeBodies    bodies;
	LrgStuff     *stuff;            /* said by lrg_rod_component_set_stuff() */
	LrgSoftRods  *rods;
	MakeSwitch    power;
	guint         tick;
	gboolean      drawn;            /* as it is now */
	gchar        *past;
	gfloat        frames[2][16];    /* where its entity and the other one were in the last step */
	gboolean      away;             /* its past is of one that was put away, and they were there: */
	gfloat        left[2][16];
	gchar        *save_id;
};

static void lrg_rod_component_saveable_init (LrgSaveableInterface *iface);
static void read_past (LrgRodComponent *self);
static void write_past (LrgRodComponent *self);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgRodComponent, lrg_rod_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_rod_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_TARGET_GUID,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_START,
	PROP_END,
	PROP_RADIUS,
	PROP_END_RADIUS,
	PROP_FLAT,
	PROP_BOXED,
	PROP_TURN,
	PROP_SEGMENTS,
	PROP_STRANDS,
	PROP_SPREAD,
	PROP_FAN,
	PROP_CURL,
	PROP_CURL_TURNS,
	PROP_BENDING_SHARE,
	PROP_COLLIDES,
	PROP_TOUCHES_ITSELF,
	PROP_LOAD,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_SNAPPED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static LrgSoftHold
hold_of (const gchar *name,
         LrgSoftHold  otherwise)
{
	if (g_strcmp0 (name, "clamped") == 0)
		return LRG_SOFT_HOLD_CLAMPED;
	if (g_strcmp0 (name, "pinned") == 0)
		return LRG_SOFT_HOLD_PINNED;
	if (g_strcmp0 (name, "free") == 0)
		return LRG_SOFT_HOLD_FREE;
	return otherwise;
}

static gfloat
find_load (LrgRodComponent *self)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; self->rods != NULL && i < lrg_soft_rods_get_n_strands (self->rods); i++)
		most = MAX (most, lrg_soft_rods_get_load (self->rods, i, 0.0, NULL, NULL));
	return (gfloat) most;
}

static void
on_snapped (LrgSoftRods     *rods,
            guint            strand,
            guint            other,
            LrgRodComponent *self)
{
	(void) rods;
	(void) strand;
	(void) other;
	self->drawn = FALSE;
	g_signal_emit (self, signals[SIGNAL_SNAPPED], 0);
}

static void
put_away (LrgRodComponent *self)
{
	if (self->rods == NULL)
		return;
	g_signal_handlers_disconnect_by_data (self->rods, self);
	if (self->bodies.world != NULL)
		(void) lrg_soft_world_remove (lrg_soft_world_get_for_level (self->bodies.world), LRG_SOFT_THING (self->rods));
	g_clear_object (&self->rods);
	self->drawn = FALSE;
}

/* What holds its two ends; FALSE while something is missing.  A body when there is one, else
 * the entity. */
static gboolean
find_ends (LrgRodComponent *self,
           LrgSoftHold      how[2])
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D *holder;

	how[0] = hold_of (self->start, LRG_SOFT_HOLD_CLAMPED);
	how[1] = hold_of (self->end, LRG_SOFT_HOLD_FREE);
	self->bodies.near = self->bodies.far = LRG_DYNAMICS_WORLD_BODY;
	holder = _lrg_soft_level_find_holder (LRG_COMPONENT (self), &self->bodies.near);
	if (holder != NULL && self->bodies.near == LRG_PHYSICS_NO_BODY)
		return FALSE;
	if (holder == NULL)
		self->bodies.near = LRG_DYNAMICS_WORLD_BODY;
	if (how[1] != LRG_SOFT_HOLD_FREE && self->guid != NULL && *self->guid != '\0')
	{
		if (self->bodies.target == NULL)
		{
			self->bodies.target = lrg_world3d_find_by_guid (self->bodies.world, self->guid);
			if (self->bodies.target == NULL)
				return FALSE;
			g_object_add_weak_pointer (G_OBJECT (self->bodies.target), (gpointer *) &self->bodies.target);
		}
		self->bodies.far = _lrg_make_body_of (self->bodies.target);
		if (self->bodies.far == LRG_PHYSICS_NO_BODY)
			self->bodies.far = LRG_DYNAMICS_WORLD_BODY;
	}
	return entity != NULL;
}

/* Frame 0 goes with its entity, frame 1 with the target. */
static void
move_frames (LrgRodComponent *self,
             gboolean         jump)
{
	gfloat frame[16];

	_lrg_soft_level_get_matrix (lrg_component_get_entity (LRG_COMPONENT (self)), frame);
	(jump ? lrg_soft_rods_jump_frame : lrg_soft_rods_set_frame) (self->rods, 0, frame);
	memcpy (self->frames[0], frame, sizeof frame);
	if (self->bodies.target != NULL)
		_lrg_soft_level_get_matrix (self->bodies.target, frame);
	else
		lrg_math3d_identity (frame);
	(jump ? lrg_soft_rods_jump_frame : lrg_soft_rods_set_frame) (self->rods, 1, frame);
	memcpy (self->frames[1], frame, sizeof frame);
}

static void
make_rods (LrgRodComponent   *self,
           const LrgSoftHold  how[2])
{
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgStuff)  stuff = _lrg_soft_level_find_stuff (LRG_COMPONENT (self), self->stuff, self->material, "mild-steel", self->power.factor);
	g_autofree gfloat   *points = g_new (gfloat, 3u * (self->segments + 1u));
	g_autofree gfloat   *radii = g_new (gfloat, self->segments + 1u);
	const gdouble        turn = (gdouble) self->turn * G_PI / 180.0;
	gfloat               a[3], b[3], flat[3];
	gdouble              way[3], side[3], up[3], size;
	guint                s, i, k;

	lrg_entity3d_transform_point (entity, self->from, a);
	if (how[1] == LRG_SOFT_HOLD_FREE)
		lrg_entity3d_transform_point (entity, self->to, b);
	else if (self->bodies.target != NULL)
		lrg_entity3d_transform_point (self->bodies.target, self->to, b);
	else
		memcpy (b, self->to, sizeof b);
	for (k = 0; k < 3; k++)
		way[k] = (gdouble) b[k] - a[k];
	size = soft_length (way);
	if (size < 1e-6)
		return;
	/* its width lies flat, and is turned from there */
	side[0] = way[2];
	side[1] = 0.0;
	side[2] = -way[0];
	if (soft_length (side) < 1e-4 * size)
	{
		side[0] = 1.0;
		side[2] = 0.0;
	}
	{
		const gdouble by = soft_length (side);

		for (k = 0; k < 3; k++)
			side[k] /= by;
	}
	for (k = 0; k < 3; k++)
		up[k] = (way[(k + 1u) % 3u] * side[(k + 2u) % 3u] - way[(k + 2u) % 3u] * side[(k + 1u) % 3u]) / size;
	for (k = 0; k < 3; k++)
	{
		const gdouble x = side[k], y = up[k];

		side[k] = lrg_det_cos (turn) * x + lrg_det_sin (turn) * y;
		up[k] = lrg_det_cos (turn) * y - lrg_det_sin (turn) * x;
		flat[k] = (gfloat) side[k];
	}
	self->rods = lrg_soft_rods_new (stuff);
	/* only there it knows of bodies that may hold it */
	_lrg_soft_level_add (self->bodies.world, LRG_SOFT_THING (self->rods), LRG_COMPONENT (self), self->material, "mild-steel");
	move_frames (self, TRUE);
	for (i = 0; i <= self->segments; i++)
	{
		const gfloat t = (gfloat) i / (gfloat) self->segments;

		radii[i] = self->radius + t * ((self->end_radius > 0.0f ? self->end_radius : self->radius) - self->radius);
	}
	for (s = 0; s < self->strands; s++)
	{
		/* evenly over a round patch, as the seeds of a sunflower */
		const gdouble about = 2.399963229728653 * s;
		const gdouble out = self->strands > 1u ? self->spread * sqrt ((s + 0.5) / self->strands) : 0.0;
		/* each begins its curl elsewhere */
		const gdouble own = 2.0 * G_PI * fmod (0.7548776662466927 * s, 1.0);
		guint         strand;

		for (i = 0; i <= self->segments; i++)
		{
			const gdouble t = (gdouble) i / self->segments;
			const gdouble wound = 2.0 * G_PI * self->curl_turns * t + own;
			const gdouble x = out * lrg_det_cos (about) * (1.0 + self->fan * t) + self->curl * (lrg_det_cos (wound) - lrg_det_cos (own));
			const gdouble y = out * lrg_det_sin (about) * (1.0 + self->fan * t) + self->curl * (lrg_det_sin (wound) - lrg_det_sin (own));

			for (k = 0; k < 3; k++)
				points[3u * i + k] = (gfloat) (a[k] + t * way[k] + x * side[k] + y * up[k]);
		}
		strand = lrg_soft_rods_add (self->rods, points, self->segments + 1u, radii, self->segments + 1u);
		if (strand == LRG_SOFT_NO_STRAND)
			continue;
		if (self->flat > 1.0f || self->boxed)
			(void) lrg_soft_rods_set_flat (self->rods, strand, self->flat, flat, self->boxed);
		if (self->bending != 1.0f)
			(void) lrg_soft_rods_set_softness (self->rods, strand, self->bending, 1.0);
		for (i = 0; i < 2; i++)
		{
			const guint      body = i == 0 ? self->bodies.near : self->bodies.far;
			const LrgSoftEnd end = i == 0 ? LRG_SOFT_END_START : LRG_SOFT_END_FAR;

			if (how[i] == LRG_SOFT_HOLD_FREE)
				continue;
			if (body != LRG_DYNAMICS_WORLD_BODY)
				(void) lrg_soft_rods_hold_body (self->rods, strand, end, how[i], body);
			else
				(void) lrg_soft_rods_hold (self->rods, strand, end, how[i], i);
		}
	}
	lrg_soft_thing_set_touches (LRG_SOFT_THING (self->rods), self->collides, self->itself);
	g_signal_connect (self->rods, "snapped", G_CALLBACK (on_snapped), self);
	self->tick = 0;
	self->drawn = FALSE;
	read_past (self);
}

/* ==== what others are told, and what is saved ==== */

static gboolean
write_state (LrgComponent   *component,
             LrgStateBuffer *buffer)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);

	if (self->rods == NULL)
		return FALSE;
	lrg_soft_thing_save_state (LRG_SOFT_THING (self->rods), buffer);
	return TRUE;
}

static gboolean
read_state (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);

	if (self->rods == NULL || !lrg_soft_thing_load_state (LRG_SOFT_THING (self->rods), buffer, NULL))
		return FALSE;
	/* bodies have other numbers in another game */
	_lrg_soft_rods_rename_bodies (self->rods, self->bodies.near, self->bodies.far);
	self->drawn = FALSE;
	return TRUE;
}

/* how it is cut, and how far it is bent for good */
static gdouble
get_mark (LrgComponent *component)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);

	return self->rods != NULL ? 1000.0 * (gdouble) (lrg_soft_rods_get_n_strands (self->rods) - self->strands) + _lrg_soft_rods_get_set (self->rods) : 0.0;
}

const SoftTold *
_lrg_rod_component_told (void)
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
	LrgRodComponent *self = LRG_ROD_COMPONENT (client);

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
	LrgRodComponent *self = LRG_ROD_COMPONENT (client);
	LrgSoftHold      how[2];
	const guint      had[2] = { self->bodies.near, self->bodies.far };

	(void) dt;
	self->bodies.physics = physics;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "soft") && self->rods != NULL)
	{
		write_past (self);
		put_away (self);
	}
	if (!self->power.on)
		return;
	if (!_lrg_soft_level_is_there (LRG_COMPONENT (self)))
	{
		if (self->rods != NULL)
			write_past (self);
		put_away (self);
		return;
	}
	if (!find_ends (self, how))
	{
		/* the body it was held by is gone: so is the hold */
		self->bodies.near = had[0];
		self->bodies.far = had[1];
		return;
	}
	if (self->rods == NULL)
		make_rods (self, how);
	if (self->rods == NULL)
		return;
	if (had[0] != self->bodies.near || had[1] != self->bodies.far)
		_lrg_soft_rods_rename_bodies (self->rods, self->bodies.near, self->bodies.far);
	move_frames (self, FALSE);
	_lrg_soft_level_refresh (self->bodies.world, LRG_SOFT_THING (self->rods), LRG_COMPONENT (self), self->tick++);
	if (!lrg_soft_thing_is_asleep (LRG_SOFT_THING (self->rods)))
		self->drawn = FALSE;
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_rod_component_late_update (LrgComponent *component,
                               gfloat        delta)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);
	LrgEntity3D     *entity = lrg_component_get_entity (component);
	LrgComponent    *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	LrgMeshData     *mesh;
	guint            body;

	(void) delta;
	/* a body draws itself; rods need an entity of their own */
	if (renderer == NULL || self->rods == NULL || self->drawn || _lrg_soft_level_find_holder (component, &body) == entity)
		return;
	self->drawn = TRUE;
	mesh = _lrg_soft_level_draw (self->rods, entity, self->boxed, self->flat);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

LrgSoftRods *
lrg_rod_component_get_rods (LrgRodComponent *self)
{
	g_return_val_if_fail (LRG_IS_ROD_COMPONENT (self), NULL);
	return self->rods;
}

/* ==== saving ==== */

static void
write_past (LrgRodComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (!write_state (LRG_COMPONENT (self), buffer))
		return;
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
	self->away = TRUE;
	memcpy (self->left, self->frames, sizeof self->left);
}

static void
read_past (LrgRodComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	gfloat                    moved[2] = { 0.0f, 0.0f };
	guint                     i, k;

	if (self->past == NULL)
		return;
	for (i = 0; self->away && i < 2; i++)
		for (k = 0; k < 16; k++)
			moved[i] = MAX (moved[i], fabsf (self->frames[i][k] - self->left[i][k]));
	if (hold_of (self->end, LRG_SOFT_HOLD_FREE) != LRG_SOFT_HOLD_FREE && MAX (moved[0], moved[1]) > 1e-3f)
	{
		/* what holds it is elsewhere now: bent as it was it does not fit between the two */
		g_clear_pointer (&self->past, g_free);
		return;
	}
	buffer = _lrg_make_from_text (self->past);
	g_clear_pointer (&self->past, g_free);
	if (!read_state (LRG_COMPONENT (self), buffer))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a rod was saved otherwise than it is described now: it is new");
	else if (moved[0] > 1e-3f)
		/* somebody put it elsewhere while it was not there: it went along */
		_lrg_soft_rods_carry (self->rods, self->left[0], self->frames[0]);
}

static const gchar *
lrg_rod_component_get_save_id (LrgSaveable *saveable)
{
	LrgRodComponent *self = (LrgRodComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "rod", &self->save_id);
}

static gboolean
lrg_rod_component_save (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgRodComponent *self = (LrgRodComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->rods != NULL)
		g_clear_pointer (&self->past, g_free);
	return TRUE;
}

static gboolean
lrg_rod_component_load (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgRodComponent *self = (LrgRodComponent *) saveable;
	g_autofree gchar *past = g_strdup (lrg_save_context_read_string (context, "past", NULL));

	(void) error;
	/* as new, and then as it was; what is not made yet waits for that */
	lrg_rod_component_repair (self);
	self->past = g_steal_pointer (&past);
	/* a save says where it was, wherever its entity is */
	self->away = FALSE;
	return TRUE;
}

static void
lrg_rod_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_rod_component_get_save_id;
	iface->save = lrg_rod_component_save;
	iface->load = lrg_rod_component_load;
}

/* ==== the object ==== */

static void
lrg_rod_component_world_entered (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);

	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_rod_component_world_exited (LrgComponent *component,
                                LrgWorld3D   *world)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (component);

	put_away (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
}

LrgRodComponent *
lrg_rod_component_new (void)
{
	return g_object_new (LRG_TYPE_ROD_COMPONENT, NULL);
}

void
lrg_rod_component_set_stuff (LrgRodComponent *self,
                             const LrgStuff *stuff)
{
	g_return_if_fail (LRG_IS_ROD_COMPONENT (self));
	lrg_stuff_free (self->stuff);
	self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : NULL;
	lrg_rod_component_repair (self);
}

void
lrg_rod_component_repair (LrgRodComponent *self)
{
	g_return_if_fail (LRG_IS_ROD_COMPONENT (self));
	put_away (self);
	g_clear_pointer (&self->past, g_free);
}

static void
lrg_rod_component_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->guid); break;
	case PROP_FROM_X: g_value_set_float (value, self->from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->to[2]); break;
	case PROP_START: g_value_set_string (value, self->start); break;
	case PROP_END: g_value_set_string (value, self->end); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_END_RADIUS: g_value_set_float (value, self->end_radius); break;
	case PROP_FLAT: g_value_set_float (value, self->flat); break;
	case PROP_BOXED: g_value_set_boolean (value, self->boxed); break;
	case PROP_TURN: g_value_set_float (value, self->turn); break;
	case PROP_SEGMENTS: g_value_set_uint (value, self->segments); break;
	case PROP_STRANDS: g_value_set_uint (value, self->strands); break;
	case PROP_SPREAD: g_value_set_float (value, self->spread); break;
	case PROP_FAN: g_value_set_float (value, self->fan); break;
	case PROP_CURL: g_value_set_float (value, self->curl); break;
	case PROP_CURL_TURNS: g_value_set_float (value, self->curl_turns); break;
	case PROP_BENDING_SHARE: g_value_set_float (value, self->bending); break;
	case PROP_COLLIDES: g_value_set_boolean (value, self->collides); break;
	case PROP_TOUCHES_ITSELF: g_value_set_boolean (value, self->itself); break;
	case PROP_LOAD: g_value_set_float (value, find_load (self)); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_rod_component_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); break;
	case PROP_TARGET_GUID: g_free (self->guid); self->guid = g_value_dup_string (value); break;
	case PROP_FROM_X: self->from[0] = g_value_get_float (value); break;
	case PROP_FROM_Y: self->from[1] = g_value_get_float (value); break;
	case PROP_FROM_Z: self->from[2] = g_value_get_float (value); break;
	case PROP_TO_X: self->to[0] = g_value_get_float (value); break;
	case PROP_TO_Y: self->to[1] = g_value_get_float (value); break;
	case PROP_TO_Z: self->to[2] = g_value_get_float (value); break;
	case PROP_START: g_free (self->start); self->start = g_value_dup_string (value); break;
	case PROP_END: g_free (self->end); self->end = g_value_dup_string (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	case PROP_END_RADIUS: self->end_radius = g_value_get_float (value); break;
	case PROP_FLAT: self->flat = g_value_get_float (value); break;
	case PROP_BOXED: self->boxed = g_value_get_boolean (value); break;
	case PROP_TURN: self->turn = g_value_get_float (value); break;
	case PROP_SEGMENTS: self->segments = g_value_get_uint (value); break;
	case PROP_STRANDS: self->strands = g_value_get_uint (value); break;
	case PROP_SPREAD: self->spread = g_value_get_float (value); break;
	case PROP_FAN: self->fan = g_value_get_float (value); break;
	case PROP_CURL: self->curl = g_value_get_float (value); break;
	case PROP_CURL_TURNS: self->curl_turns = g_value_get_float (value); break;
	case PROP_BENDING_SHARE: self->bending = g_value_get_float (value); break;
	case PROP_COLLIDES: self->collides = g_value_get_boolean (value); break;
	case PROP_TOUCHES_ITSELF: self->itself = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_TARGET_GUID)
		_lrg_make_forget_target (&self->bodies);
	/* another one: made in the next step */
	lrg_rod_component_repair (self);
}

static void
lrg_rod_component_finalize (GObject *object)
{
	LrgRodComponent *self = LRG_ROD_COMPONENT (object);

	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	lrg_stuff_free (self->stuff);
	g_free (self->material);
	g_free (self->guid);
	g_free (self->start);
	g_free (self->end);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_rod_component_parent_class)->finalize (object);
}

static void
lrg_rod_component_class_init (LrgRodComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_rod_component_finalize;
	object_class->get_property = lrg_rod_component_get_property;
	object_class->set_property = lrg_rod_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_rod_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_rod_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_rod_component_late_update;

	/**
	 * LrgRodComponent:material:
	 *
	 * What it is made of, by name (lrg_stuff_find()); empty for what its entity says it is made
	 * of, or else mild steel.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgRodComponent:target-guid:
	 *
	 * The entity its far end is held by, when it is held; empty for the level itself.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The other entity", NULL, flags);

	/**
	 * LrgRodComponent:from-x:
	 *
	 * Its start in the space of its entity, x in metres.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its start, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRodComponent:from-y:
	 *
	 * Its start, y.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its start, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRodComponent:from-z:
	 *
	 * Its start, z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its start, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRodComponent:to-x:
	 *
	 * Its end, x in metres: in the space of the target or of the level when it is held there, in
	 * that of its own entity when it is free.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "Its end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRodComponent:to-y:
	 *
	 * Its end, y.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "Its end, y", -G_MAXFLOAT, G_MAXFLOAT, 1.0f, flags);

	/**
	 * LrgRodComponent:to-z:
	 *
	 * Its end, z.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "Its end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgRodComponent:start:
	 *
	 * How its start is held: `clamped`, `pinned` (it may turn) or `free`.
	 *
	 * Since: 0.45
	 */
	properties[PROP_START] = g_param_spec_string ("start", NULL, "How its start is held", "clamped", flags);

	/**
	 * LrgRodComponent:end:
	 *
	 * How its far end is held.
	 *
	 * Since: 0.45
	 */
	properties[PROP_END] = g_param_spec_string ("end", NULL, "How its end is held", "free", flags);

	/**
	 * LrgRodComponent:radius:
	 *
	 * Metres: half of its thickness at the start.
	 *
	 * Since: 0.45
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "Half its thickness, m", 0.000001f, 10.0f, 0.005f, flags);

	/**
	 * LrgRodComponent:end-radius:
	 *
	 * Metres: half of its thickness at the end; 0: as at the start.
	 *
	 * Since: 0.45
	 */
	properties[PROP_END_RADIUS] = g_param_spec_float ("end-radius", NULL, "The same at its end", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgRodComponent:flat:
	 *
	 * How many times wider than thick it is.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FLAT] = g_param_spec_float ("flat", NULL, "Width by thickness", 1.0f, 1000.0f, 1.0f, flags);

	/**
	 * LrgRodComponent:boxed:
	 *
	 * Whether it is cut square, as a slat, and not round.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BOXED] = g_param_spec_boolean ("boxed", NULL, "Cut square", FALSE, flags);

	/**
	 * LrgRodComponent:turn:
	 *
	 * Degrees that its width is turned about its line; at 0 it lies flat.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TURN] = g_param_spec_float ("turn", NULL, "Degrees about its line", -180.0f, 180.0f, 0.0f, flags);

	/**
	 * LrgRodComponent:segments:
	 *
	 * How finely it is cut.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SEGMENTS] = g_param_spec_uint ("segments", NULL, "Pieces", 1, 512, 16, flags);

	/**
	 * LrgRodComponent:strands:
	 *
	 * How many of them stand beside each other.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STRANDS] = g_param_spec_uint ("strands", NULL, "How many", 1, 4096, 1, flags);

	/**
	 * LrgRodComponent:spread:
	 *
	 * Metres: how far from the middle one the starts of the others are at most.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SPREAD] = g_param_spec_float ("spread", NULL, "Metres round the start", 0.0f, 100.0f, 0.02f, flags);

	/**
	 * LrgRodComponent:fan:
	 *
	 * How much farther apart their ends are than their starts; 0: they are parallel.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FAN] = g_param_spec_float ("fan", NULL, "How far they fan out", -1.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgRodComponent:curl:
	 *
	 * Metres: how far it winds round its own line, at rest.
	 *
	 * Since: 0.45
	 */
	properties[PROP_CURL] = g_param_spec_float ("curl", NULL, "Metres it winds by", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgRodComponent:curl-turns:
	 *
	 * How many times it winds.
	 *
	 * Since: 0.45
	 */
	properties[PROP_CURL_TURNS] = g_param_spec_float ("curl-turns", NULL, "Turns", 0.0f, 1000.0f, 3.0f, flags);

	/**
	 * LrgRodComponent:bending-share:
	 *
	 * How hard it is to bend by what a solid one of its thickness is: little for a rope.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BENDING_SHARE] = g_param_spec_float ("bending-share", NULL, "Bending by that of a solid one", 0.0001f, 100.0f, 1.0f, flags);

	/**
	 * LrgRodComponent:collides:
	 *
	 * Whether it touches bodies and other soft things.
	 *
	 * Since: 0.45
	 */
	properties[PROP_COLLIDES] = g_param_spec_boolean ("collides", NULL, "Touches others", TRUE, flags);

	/**
	 * LrgRodComponent:touches-itself:
	 *
	 * Whether its strands touch each other.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TOUCHES_ITSELF] = g_param_spec_boolean ("touches-itself", NULL, "Touches itself", FALSE, flags);

	/**
	 * LrgRodComponent:load:
	 *
	 * The largest stress at its start by what it yields at; 1: it stays bent.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "Stress by what yields", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgRodComponent::snapped:
	 * @self: an #LrgRodComponent
	 *
	 * One of its strands is in two.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_rod_component_init (LrgRodComponent *self)
{
	self->start = g_strdup ("clamped");
	self->end = g_strdup ("free");
	self->to[1] = 1.0f;
	self->radius = 0.005f;
	self->flat = 1.0f;
	self->segments = 16;
	self->strands = 1;
	self->spread = 0.02f;
	self->curl_turns = 3.0f;
	self->bending = 1.0f;
	self->collides = TRUE;
}
