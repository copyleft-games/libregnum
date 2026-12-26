/* lrg-fastening-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFasteningComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../physics/lrg-joint-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-fastening-component.h"
#include "lrg-fastening-private.h"
#include "lrg-make-level-private.h"
#include "lrg-strike-level-private.h"
#include "lrg-substance-parts.h"

struct _LrgFasteningComponent
{
	LrgComponent parent_instance;

	gchar       *law;
	gchar       *path;
	gchar       *near_name;
	gchar       *far_name;
	gchar       *guid;
	gfloat       anchor[3];
	gfloat       axis[3];
	guint        columns;
	guint        rows;
	gfloat       width;
	gfloat       height;
	gfloat       near_thickness;
	gfloat       far_thickness;
	gfloat       diameter;
	gfloat       length;
	gfloat       quality;
	gfloat       hole;
	gfloat       edge;
	gfloat       end;
	gfloat       grain_near;
	gfloat       grain_far;
	gboolean     into_end;
	gfloat       time_scale;
	gboolean     sounds;

	MakeBodies   bodies;
	LrgFastening *kind;             /* nullable: in the place of @law and @path */
	LrgStuff    *near;              /* said by lrg_fastening_component_set_stuffs() */
	LrgStuff    *far;
	LrgFastened *fastened;
	LrgJoint    *joint;
	guint        joined[2];         /* the bodies @joint is between */
	gfloat       slid[3];           /* m the far part has gone, in the space of the joint */
	gdouble      crept;             /* m of slip of @fastened that are in @slid */
	gdouble      way[3];            /* N it was loaded with last, in the space of @fastened */
	gfloat       play;              /* m the joint has been given */
	gdouble      parting[3];        /* m/s the far part went away with before this step */
	gfloat       held[2][3];        /* N on the far part in the last step but one, and the last */
	gboolean     gave_way;          /* in the last step */
	MakeSwitch   power;
	gdouble      quiet;             /* s since it was asked for its sound or state */
	gboolean     failed;            /* it cannot be made: said once */
	gboolean     off;
	gchar       *past;              /* saved, waits for the joint to be made */
	gchar       *save_id;
};

static const gdouble no_turn[3] = { 0.0, 0.0, 0.0 };

static void lrg_fastening_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFasteningComponent, lrg_fastening_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_fastening_component_saveable_init))

enum
{
	PROP_0,
	PROP_LAW,
	PROP_FILE_PATH,
	PROP_NEAR_MATERIAL,
	PROP_FAR_MATERIAL,
	PROP_TARGET_GUID,
	PROP_ANCHOR_X,
	PROP_ANCHOR_Y,
	PROP_ANCHOR_Z,
	PROP_AXIS_X,
	PROP_AXIS_Y,
	PROP_AXIS_Z,
	PROP_COLUMNS,
	PROP_ROWS,
	PROP_WIDTH,
	PROP_HEIGHT,
	PROP_NEAR_THICKNESS,
	PROP_FAR_THICKNESS,
	PROP_DIAMETER,
	PROP_LENGTH,
	PROP_QUALITY,
	PROP_HOLE,
	PROP_EDGE_DISTANCE,
	PROP_END_DISTANCE,
	PROP_GRAIN_NEAR,
	PROP_GRAIN_FAR,
	PROP_INTO_END,
	PROP_TIME_SCALE,
	PROP_SOUNDS,
	PROP_LOAD,
	PROP_LEFT,
	N_PROPS
};

enum
{
	SIGNAL_GAVE,
	SIGNAL_BROKEN,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void
drop_joint (LrgFasteningComponent *self)
{
	if (self->joint != NULL && self->bodies.physics != NULL && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self->joint)))
		lrg_dynamics_world_remove_constraint (self->bodies.physics, LRG_PHYSICS_CONSTRAINT (self->joint));
	g_clear_object (&self->joint);
}

static void
read_past (LrgFasteningComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     k;

	if (self->fastened == NULL || self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	if (lrg_fastened_load_state (self->fastened, buffer, &error))
	{
		for (k = 0; k < 3; k++)
		{
			/* read once: CLAMP is a macro */
			const gfloat slid = lrg_state_buffer_read_float (buffer);

			self->slid[k] = isfinite (slid) ? CLAMP (slid, -10.0f, 10.0f) : 0.0f;
		}
		self->crept = lrg_fastened_get_slip (self->fastened);
		self->off = lrg_fastened_get_left (self->fastened) == 0;
		drop_joint (self);
	}
	if (error == NULL)
		lrg_state_buffer_check (buffer, &error);
	if (error != NULL)
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a joint was saved otherwise: %s", error->message);
	g_clear_pointer (&self->past, g_free);
}

static void
write_past (LrgFasteningComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	guint                     k;

	if (self->fastened == NULL)
		return;                 /* what was loaded and not used yet stays */
	lrg_fastened_save_state (self->fastened, buffer);
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_float (buffer, self->slid[k]);
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
}

static LrgStuff *
stuff_of (const LrgStuff *said,
          const gchar    *name,
          LrgEntity3D    *entity)
{
	LrgStuff *stuff = said != NULL ? lrg_stuff_copy (said) : lrg_stuff_find (name);

	/* what it weighs by; something has to be there for a nail to hold in */
	if (stuff == NULL)
		stuff = _lrg_make_stuff_of (entity);
	if (stuff == NULL)
		stuff = lrg_stuff_find ("pine");
	return stuff != NULL ? stuff : lrg_stuff_new ();
}

/* The settings of the part "joints", into the fastening; what its file says wins. */
static void
apply_settings (LrgFasteningComponent *self,
                LrgFastening          *fastening)
{
	static const gchar *const constants[] = { "shrinks", "bearing", "bending", "splitting" };
	GObject                  *thing = G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)));
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (constants); i++)
		if (isnan (lrg_fastening_get_number (fastening, constants[i], NAN)))
			lrg_fastening_set_number (fastening, constants[i], lrg_substance_part_get_setting (thing, "joints", constants[i]));
	lrg_fastening_set_number (fastening, "quality", self->power.factor * (self->quality != 1.0f ? self->quality : lrg_fastening_get_number (fastening, "quality", 1.0)));
	lrg_fastening_set_number (fastening, "gives", lrg_substance_part_get_setting (thing, "joints", "gives"));
	lrg_fastening_set_number (fastening, "works-loose", lrg_substance_part_get_setting (thing, "joints", "loosens"));
}

static gboolean
make_fastened (LrgFasteningComponent *self)
{
	g_autoptr(LrgFastening) fastening = NULL;
	g_autoptr(LrgStuff)     near = NULL;
	g_autoptr(LrgStuff)     far = NULL;
	g_autoptr(GError)       error = NULL;

	if (self->kind != NULL)
		/* the settings go into it below, which would add up in the one that is kept */
		fastening = _lrg_fastening_copy (self->kind);
	else if (self->path != NULL && *self->path != '\0')
	{
		fastening = lrg_fastening_new_from_file (self->path, NULL, NULL, &error);
		if (fastening == NULL)
		{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a joint cannot be made: %s", error->message);
			return FALSE;
		}
	}
	else
		fastening = lrg_fastening_new (self->law);
	if (self->diameter > 0.0f)
		lrg_fastening_set_number (fastening, "diameter", self->diameter);
	if (self->length > 0.0f)
		lrg_fastening_set_number (fastening, "length", self->length);
	if (self->hole > 0.0f)
		lrg_fastening_set_number (fastening, "hole", self->hole);
	if (self->edge > 0.0f)
		lrg_fastening_set_number (fastening, "edge-distance", self->edge);
	if (self->end > 0.0f)
		lrg_fastening_set_number (fastening, "end-distance", self->end);
	apply_settings (self, fastening);
	near = stuff_of (self->near, self->near_name, lrg_component_get_entity (LRG_COMPONENT (self)));
	far = stuff_of (self->far, self->far_name, self->bodies.target);
	self->fastened = lrg_fastened_new (fastening, near, self->near_thickness, far, self->far_thickness);
	lrg_fastened_set_layout (self->fastened, self->columns, self->rows, self->width, self->height);
	lrg_fastened_set_grain (self->fastened, self->grain_near * G_PI / 180.0, self->grain_far * G_PI / 180.0, self->into_end ? 0.0 : 0.5 * G_PI);
	return TRUE;
}

/* The joint in the place the two are in, or as far from it as it has slid. */
static gboolean
make_joint (LrgFasteningComponent  *self,
            GError                **error)
{
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat              rotation[4];
	gfloat              anchor[3];
	gfloat              axis[3];
	gfloat              side[3];
	gfloat              length = 0.0f;
	guint               thin = 0;
	guint               k;

	lrg_entity3d_transform_point (entity, self->anchor, anchor);
	lrg_entity3d_get_world_rotation (entity, rotation);
	lrg_math3d_quat_rotate_vector (rotation, self->axis, axis);
	length = sqrtf (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	for (k = 0; k < 3; k++)
	{
		axis[k] = length > 1e-6f ? axis[k] / length : (k == 1 ? -1.0f : 0.0f);
		if (fabsf (axis[k]) < fabsf (axis[thin]))
			thin = k;
	}
	for (k = 0; k < 3; k++)
		side[k] = (k == thin ? 1.0f : 0.0f) - axis[thin] * axis[k];
	/* x of the frame is the way the nails go */
	self->joint = lrg_joint_new_in_world (self->bodies.physics, LRG_JOINT_FIXED, self->bodies.near, self->bodies.far, anchor, axis, side, error);
	if (self->joint == NULL)
		return FALSE;
	if (!lrg_dynamics_world_add_constraint (self->bodies.physics, LRG_PHYSICS_CONSTRAINT (self->joint), NULL, error))
	{
		g_clear_object (&self->joint);
		return FALSE;
	}
	self->joined[0] = self->bodies.near;
	self->joined[1] = self->bodies.far;
	self->play = 0.0f;
	self->gave_way = FALSE;
	memset (self->parting, 0, sizeof self->parting);
	memset (self->held, 0, sizeof self->held);
	return TRUE;
}

/* The same joint with the far part @by further on, and @turned; bodies follow it. */
static void
shift_joint (LrgFasteningComponent *self,
             const gfloat          *by,
             const gfloat          *turned)
{
	gfloat at[3];
	gfloat turn[4];
	gfloat next[4];
	gfloat moved[3];
	guint  k;

	lrg_joint_get_frame_a (self->joint, at, turn);
	lrg_math3d_quat_rotate_vector (turn, by, moved);
	for (k = 0; k < 3; k++)
	{
		at[k] += moved[k];
		self->slid[k] += by[k];
	}
	if (turned != NULL)
		lrg_math3d_quat_multiply (turn, turned, next);
	else
		memcpy (next, turn, sizeof next);
	_lrg_joint_set_frame_a (self->joint, at, next);
}

/* Where the far frame is in the near one. */
static void
find_offset (LrgFasteningComponent *self,
             gfloat                *out_moved,
             gfloat                *out_turned,
             gfloat                *out_anchor)
{
	gfloat at[2][3];
	gfloat turn[2][4];
	gfloat body[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat world[2][4];
	gdouble place[2][3];
	gfloat d[3];
	guint  k;

	lrg_joint_get_frame_a (self->joint, at[0], turn[0]);
	lrg_joint_get_frame_b (self->joint, at[1], turn[1]);
	for (k = 0; k < 2; k++)
	{
		const gfloat still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		memcpy (body, still, sizeof body);
		if (self->joined[k] != LRG_DYNAMICS_WORLD_BODY)
			lrg_dynamics_world_get_orientation (self->bodies.physics, self->joined[k], body, NULL);
		lrg_math3d_quat_multiply (body, turn[k], world[k]);
		_lrg_make_body_point (&self->bodies, self->joined[k], at[k], place[k]);
	}
	for (k = 0; k < 3; k++)
	{
		d[k] = (gfloat) (place[1][k] - place[0][k]);
		out_anchor[k] = (gfloat) place[1][k];
		world[0][k] = -world[0][k];
	}
	lrg_math3d_quat_rotate_vector (world[0], d, out_moved);
	lrg_math3d_quat_multiply (world[0], world[1], out_turned);
	if (out_turned[3] < 0.0f)
		for (k = 0; k < 4; k++)
			out_turned[k] = -out_turned[k];
}

/* How fast the far part goes away from the near one, in the world. */
static void
find_parting (LrgFasteningComponent *self,
              gdouble               *out)
{
	gfloat at[3];
	gfloat turn[4];
	guint  side;
	guint  k;

	out[0] = out[1] = out[2] = 0.0;
	for (side = 0; side < 2; side++)
	{
		gdouble place[3];
		gfloat  middle[3];
		gfloat  v[3];
		gfloat  w[3];
		gfloat  arm[3];

		if (self->joined[side] == LRG_DYNAMICS_WORLD_BODY)
			continue;
		if (side == 0)
			lrg_joint_get_frame_a (self->joint, at, turn);
		else
			lrg_joint_get_frame_b (self->joint, at, turn);
		_lrg_make_body_point (&self->bodies, self->joined[side], at, place);
		if (!lrg_dynamics_world_get_position (self->bodies.physics, self->joined[side], middle, NULL) ||
		    !lrg_dynamics_world_get_linear_velocity (self->bodies.physics, self->joined[side], v, NULL) ||
		    !lrg_dynamics_world_get_angular_velocity (self->bodies.physics, self->joined[side], w, NULL))
			continue;
		for (k = 0; k < 3; k++)
			arm[k] = (gfloat) place[k] - middle[k];
		for (k = 0; k < 3; k++)
			out[k] += (side == 0 ? -1.0 : 1.0) * ((gdouble) v[k] + w[(k + 1u) % 3u] * arm[(k + 2u) % 3u] - w[(k + 2u) % 3u] * arm[(k + 1u) % 3u]);
	}
}

/* A blow that is over within the step: it parts the two with @speed along @way, a unit
 * vector in the world, and the joint, which bore @bears N that way before, has stopped that at once.  In truth it gives while
 * it does.  A spring of its stiffness would push back with speed x root (k m); if that is
 * more than it holds, what is left of the energy goes into bending nails.  @turn turns
 * the world into the space of the joint.  Returns how many let go. */
static guint
take_blow (LrgFasteningComponent *self,
           const gdouble         *way,
           gdouble                speed,
           gdouble                bears,
           const gfloat          *turn,
           gfloat                *out_moved)
{
	const gfloat towards[3] = { (gfloat) way[0], (gfloat) way[1], (gfloat) way[2] };
	const gdouble light = _lrg_joint_get_yielding (self->joint, towards);
	gfloat       local[3];
	gdouble      by[3];
	gdouble      along[3];
	gdouble      most[2];
	gdouble      stiff[2];
	gdouble      holds;
	gdouble      spring;
	gdouble      energy;
	gdouble      gives;
	gdouble      before;
	gdouble      left;
	gdouble      held;
	guint        gone;
	guint        k;

	memset (out_moved, 0, 3u * sizeof (gfloat));
	if (light <= 0.0 || speed <= 0.0)
		return 0;
	lrg_math3d_quat_rotate_vector (turn, towards, local);
	for (k = 0; k < 3; k++)
		along[(k + 2u) % 3u] = local[k];
	lrg_fastened_get_limits (self->fastened, along, &most[0], &most[1], NULL, NULL);
	_lrg_fastened_get_stiffness (self->fastened, &stiff[0], &stiff[1]);
	along[2] = MAX (along[2], 0.0);         /* pressed together it holds whatever comes */
	{
		const gdouble across = hypot (along[0], along[1]);
		const gdouble used = hypot (along[2] / MAX (most[0], 1e-9), across / MAX (most[1], 1e-9));

		if (used <= 0.0)
			return 0;
		/* less what it bore already */
		holds = MAX (1.0 / used - bears, 0.05 / used);
		spring = MAX (across * across * stiff[1] + along[2] * along[2] * stiff[0], 1e-3);
	}
	if (speed * sqrt (spring / light) <= holds)
		return 0;
	energy = 0.5 * speed * speed / light;
	gives = energy / holds - 0.5 * holds / spring;
	if (gives <= 0.0)
		return 0;
	for (k = 0; k < 3; k++)
		by[k] = along[k] * gives;
	before = lrg_fastened_get_work (self->fastened);
	gone = lrg_fastened_slide (self->fastened, by, no_turn, &held);
	left = 1.0 - (lrg_fastened_get_work (self->fastened) - before) / energy;
	if (lrg_fastened_get_left (self->fastened) == 0)
	{
		/* torn off: it goes on with what the joint did not take */
		const gdouble push = speed / light * sqrt (CLAMP (left, 0.0, 1.0));
		gdouble       place[3];
		gfloat        at[3];
		gfloat        anchor[3];
		gfloat        frame[4];
		gfloat        impulse[2][3];

		lrg_joint_get_frame_b (self->joint, at, frame);
		_lrg_make_body_point (&self->bodies, self->joined[1], at, place);
		for (k = 0; k < 3; k++)
		{
			anchor[k] = (gfloat) place[k];
			impulse[1][k] = (gfloat) (push * way[k]);
			impulse[0][k] = -impulse[1][k];
		}
		for (k = 0; k < 2; k++)
			if (self->joined[k] != LRG_DYNAMICS_WORLD_BODY)
				lrg_dynamics_world_apply_impulse (self->bodies.physics, self->joined[k], impulse[k], anchor, NULL);
		return gone;
	}
	for (k = 0; k < 3; k++)
		out_moved[k] = (gfloat) by[(k + 2u) % 3u];
	return gone;
}

/* How much the joint may hold with in the coming step. */
static void
set_limits (LrgFasteningComponent *self)
{
	const gfloat play = 0.5f * (gfloat) lrg_fastened_get_play (self->fastened);
	gdouble      most[4];

	lrg_fastened_get_limits (self->fastened, self->way, &most[0], &most[1], &most[2], &most[3]);
	_lrg_joint_set_most (self->joint, (gfloat) MIN (most[0], 1e30), (gfloat) MIN (most[1], 1e30), (gfloat) MIN (most[2], 1e30), (gfloat) MIN (most[3], 1e30));
	if (play != self->play)
	{
		lrg_joint_set_limits (self->joint, LRG_JOINT_AXIS_TRANSLATION_Y, -play, play);
		lrg_joint_set_limits (self->joint, LRG_JOINT_AXIS_TRANSLATION_Z, -play, play);
		self->play = play;
	}
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (client);

	(void) old_physics;
	drop_joint (self);
	self->bodies.physics = new_physics;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (client);
	g_autoptr(GError)      error = NULL;

	(void) dt;
	self->bodies.physics = physics;
	if (self->off || self->failed)
		return;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "joints") && self->fastened != NULL && self->power.on)
	{
		/* its constants may be others now: a joint like it, that has been through the
		 * same */
		write_past (self);
		g_clear_object (&self->fastened);
	}
	if (!self->power.on)
	{
		drop_joint (self);
		return;
	}
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)) || !lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (LRG_COMPONENT (self))) ||
	    !_lrg_make_find_bodies (&self->bodies, LRG_COMPONENT (self), self->guid))
	{
		drop_joint (self);
		return;
	}
	if (self->joint != NULL && (self->joined[0] != self->bodies.near || self->joined[1] != self->bodies.far ||
	                            !lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self->joint))))
		drop_joint (self);
	if (self->fastened == NULL)
	{
		if (!make_fastened (self))
		{
			self->failed = TRUE;
			return;
		}
		read_past (self);
		if (self->off)
			return;
	}
	if (self->joint == NULL && !make_joint (self, &error))
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a joint cannot be made: %s", error->message);
		self->failed = TRUE;
	}
	if (self->joint != NULL)
	{
		set_limits (self);
		find_parting (self, self->parting);
	}
}

static void
sound_of (LrgFasteningComponent *self)
{
	LrgSoundingPlate   plate;
	g_autoptr(LrgStuff) near = NULL;
	gfloat             place[3];
	gfloat             anchor[3];
	LrgAirPulse       *sound;
	gdouble            loudness;
	guint              k;

	if (!self->sounds)
		return;
	lrg_entity3d_transform_point (lrg_component_get_entity (LRG_COMPONENT (self)), self->anchor, anchor);
	for (k = 0; k < 3; k++)
		place[k] = anchor[k];
	near = stuff_of (self->near, self->near_name, lrg_component_get_entity (LRG_COMPONENT (self)));
	/* what it is fastened to is a good deal larger than the joint */
	lrg_sounding_plate_init (&plate, near, CLAMP (4.0 * self->width, 0.3, 4.0), CLAMP (3.0 * self->height, 0.2, 3.0), MAX (self->near_thickness, 0.001f));
	sound = lrg_fastened_make_sound (self->fastened, &plate, place, lrg_world3d_get_fixed_time (self->bodies.world));
	loudness = lrg_substance_part_get_setting (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "joints", "loudness");
	if (sound != NULL && loudness != 1.0)
		sound = _lrg_make_louder (sound, loudness);
	_lrg_make_emit (self->bodies.world, sound);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (client);
	gfloat                 frame[4];
	gfloat                 at[3];
	gfloat                 body[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat                 turn[4];
	gfloat                 raw[2][3];
	gfloat                 turned[2][3];
	gdouble                force[3];
	gdouble                torque[3];
	gdouble                slip;
	gdouble                size;
	guint                  gone;
	guint                  k;

	if (self->joint == NULL || self->fastened == NULL || self->off)
		return;
	lrg_joint_get_applied_force (self->joint, raw[0]);
	lrg_joint_get_applied_torque (self->joint, raw[1]);
	lrg_joint_get_frame_a (self->joint, at, frame);
	if (self->joined[0] != LRG_DYNAMICS_WORLD_BODY)
		lrg_dynamics_world_get_orientation (physics, self->joined[0], body, NULL);
	lrg_math3d_quat_multiply (body, frame, turn);
	for (k = 0; k < 3; k++)
		turn[k] = -turn[k];
	lrg_math3d_quat_rotate_vector (turn, raw[0], turned[0]);
	lrg_math3d_quat_rotate_vector (turn, raw[1], turned[1]);
	/* The joint holds the far part with this; what tries to take it away is the
	 * opposite.  Its x is the z of LrgFastened, y and z are x and y there. */
	for (k = 0; k < 3; k++)
	{
		force[(k + 2u) % 3u] = -turned[0][k];
		torque[(k + 2u) % 3u] = -turned[1][k];
	}
	memcpy (self->way, force, sizeof self->way);
	self->quiet += dt;
	if (self->quiet >= 1.0)
	{
		gdouble a[4];
		gdouble b[4];
		gdouble temperature;

		/* its nails rust like the side that rusts more */
		_lrg_make_read_condition (lrg_component_get_entity (LRG_COMPONENT (self)), &a[0], &a[1], &a[2], &a[3]);
		_lrg_make_read_condition (self->bodies.target, &b[0], &b[1], &b[2], &b[3]);
		temperature = isfinite (a[0]) && isfinite (b[0]) ? 0.5 * (a[0] + b[0]) : isfinite (a[0]) ? a[0] : b[0];
		lrg_fastened_set_state (self->fastened, temperature, fmax (a[1], b[1]), a[2], b[2], fmax (a[2], b[2]));
		lrg_fastened_set_rot (self->fastened, a[3], b[3]);
		self->quiet = 0.0;
		if (lrg_fastened_get_slip (self->fastened) > 0.0)
			sound_of (self);
	}
	if (_lrg_joint_take_yielded (self->joint))
	{
		/* it could not hold them, and has given: that takes energy out of a blow */
		gfloat  moved[3];
		gfloat  turned[4];
		gfloat  anchor[3];
		gdouble by[3];
		gdouble around[3];
		gdouble held;
		gdouble last = 0.0;
		gfloat  extra[3] = { 0.0f, 0.0f, 0.0f };

		find_offset (self, moved, turned, anchor);
		{
			/* It went on with the speed it had at first and ended with less; bodies are put
			 * where they would be with the last.  Nails feel the way between. */
			gdouble now[3];
			gfloat  slower[3];
			gfloat  more[3];

			find_parting (self, now);
			last = make_length (now);
			for (k = 0; k < 3; k++)
				slower[k] = (gfloat) (0.5 * dt * (self->parting[k] - now[k]));
			lrg_math3d_quat_rotate_vector (turn, slower, more);
			if (more[0] * moved[0] + more[1] * moved[1] + more[2] * moved[2] >= 0.0f)
				for (k = 0; k < 3; k++)
					extra[k] = more[k];
		}
		/* in a hole that is too large it goes to and fro for nothing */
		for (k = 1; k < 3; k++)
			moved[k] = moved[k] > self->play ? moved[k] - self->play : moved[k] < -self->play ? moved[k] + self->play : 0.0f;
		for (k = 0; k < 3; k++)
		{
			by[(k + 2u) % 3u] = (gdouble) moved[k] + extra[k];
			around[(k + 2u) % 3u] = 2.0 * turned[k];
		}
		gone = lrg_fastened_slide (self->fastened, by, around, &held);
		if (lrg_fastened_get_left (self->fastened) == 0 && held < 1.0)
		{
			/* It was torn off before the step was over; what it held with after that is
			 * given back.  @held is a share of the way: slowing down evenly from @first
			 * to @last it took this share of the time. */
			const gdouble first = make_length (self->parting);
			const gdouble slows = first - last;
			const gdouble time = slows > 1e-6 * first && first > 0.0 ? (first - sqrt (MAX (first * first - (first * first - last * last) * held, 0.0))) / slows : held;
			gfloat back[2][3];
			gfloat spin[2][3];

			for (k = 0; k < 3; k++)
			{
				back[0][k] = raw[0][k] * dt * (gfloat) (1.0 - time);
				back[1][k] = -back[0][k];
				spin[0][k] = raw[1][k] * dt * (gfloat) (1.0 - time);
				spin[1][k] = -spin[0][k];
			}
			for (k = 0; k < 2; k++)
				if (self->joined[k] != LRG_DYNAMICS_WORLD_BODY)
				{
					lrg_dynamics_world_apply_impulse (physics, self->joined[k], back[k], anchor, NULL);
					lrg_dynamics_world_apply_angular_impulse (physics, self->joined[k], spin[k], NULL);
				}
		}
		else
			shift_joint (self, moved, turned);
		self->crept = lrg_fastened_get_slip (self->fastened);
		self->gave_way = TRUE;
	}
	else
	{
		gfloat  moved[3];
		gdouble way[3];
		gdouble speed;
		gdouble spike;
		guint   torn;
		gboolean struck;

		/* what it was struck with before the step ... */
		speed = make_length (self->parting);
		for (k = 0; k < 3; k++)
			way[k] = speed > 0.0 ? self->parting[k] / speed : 0.0;
		if (self->play > 0.0f)
			speed = 0.0;            /* it may still have some way to go */
		struck = speed > 0.01;
		torn = struck ? take_blow (self, way, speed, MAX (-(way[0] * self->held[1][0] + way[1] * self->held[1][1] + way[2] * self->held[1][2]), 0.0), turn, moved) : 0;
		/* ... or within the last one: a force that was there for that step alone */
		if (!struck && !self->gave_way)
		{
			const gdouble f[3] = { -self->held[1][0], -self->held[1][1], -self->held[1][2] };
			const gdouble size1 = make_length (f);
			gdouble       beside[2] = { 0.0, 0.0 };

			for (k = 0; k < 3; k++)
			{
				way[k] = size1 > 0.0 ? f[k] / size1 : 0.0;
				beside[0] -= way[k] * self->held[0][k];
				beside[1] -= way[k] * raw[0][k];
			}
			spike = size1 - MAX (MAX (beside[0], beside[1]), 0.0);
			if (spike > 0.0)
			{
				const gfloat towards[3] = { (gfloat) way[0], (gfloat) way[1], (gfloat) way[2] };

				torn = take_blow (self, way, spike * dt * _lrg_joint_get_yielding (self->joint, towards), MAX (MAX (beside[0], beside[1]), 0.0), turn, moved);
				struck = TRUE;
			}
		}
		if (struck && lrg_fastened_get_left (self->fastened) > 0 && (moved[0] != 0.0f || moved[1] != 0.0f || moved[2] != 0.0f))
		{
			shift_joint (self, moved, NULL);
			self->crept = lrg_fastened_get_slip (self->fastened);
		}
		/* one that was seen coming is not to be found again as a force that is gone */
		self->gave_way = struck;
		gone = torn + (lrg_fastened_get_left (self->fastened) == 0 ? 0 : lrg_fastened_load (self->fastened, force, torque, dt * self->time_scale * lrg_substance_part_get_setting (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "joints", "ageing")));
	}
	memcpy (self->held[0], self->held[1], sizeof self->held[0]);
	memcpy (self->held[1], raw[0], sizeof self->held[1]);
	if (gone > 0)
	{
		g_autoptr(LrgFastened) held = g_object_ref (self->fastened);

		sound_of (self);
		g_signal_emit (self, signals[SIGNAL_GAVE], 0, gone);
		/* whoever hears it may have repaired it, or taken it away */
		if (self->fastened != held || self->joint == NULL)
			return;
		if (lrg_fastened_get_left (self->fastened) == 0)
		{
			self->off = TRUE;
			drop_joint (self);
			g_signal_emit (self, signals[SIGNAL_BROKEN], 0);
			return;
		}
	}
	/* what has crept moves the two apart, a fifth of a millimetre at a time */
	size = make_length (force);
	slip = lrg_fastened_get_slip (self->fastened) - self->crept;
	if (slip > 2e-4 && size > 0.0 && self->joint != NULL)
	{
		gfloat by[3];

		for (k = 0; k < 3; k++)
			by[k] = (gfloat) (slip * force[(k + 2u) % 3u] / size);
		by[0] = MAX (by[0], 0.0f);      /* not into each other */
		shift_joint (self, by, NULL);
		self->crept += slip;
	}
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_fastening_component_world_entered (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (component);

	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_fastening_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (component);

	drop_joint (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
}

LrgFasteningComponent *
lrg_fastening_component_new (const gchar *law)
{
	return g_object_new (LRG_TYPE_FASTENING_COMPONENT, "law", law != NULL ? law : "nail", NULL);
}

void
lrg_fastening_component_set_stuffs (LrgFasteningComponent *self,
                                    const LrgStuff        *near,
                                    const LrgStuff        *far)
{
	g_return_if_fail (LRG_IS_FASTENING_COMPONENT (self));
	lrg_stuff_free (self->near);
	lrg_stuff_free (self->far);
	self->near = near != NULL ? lrg_stuff_copy (near) : NULL;
	self->far = far != NULL ? lrg_stuff_copy (far) : NULL;
	lrg_fastening_component_repair (self);
}

void
_lrg_fastening_component_set_kind (LrgFasteningComponent *self,
                                   LrgFastening          *fastening)
{
	g_set_object (&self->kind, fastening);
	lrg_fastening_component_repair (self);
}

gchar *
_lrg_fastening_component_get_past (LrgFasteningComponent *self)
{
	write_past (self);
	return g_strdup (self->past);
}

void
_lrg_fastening_component_set_past (LrgFasteningComponent *self,
                                   const gchar           *past)
{
	g_free (self->past);
	self->past = g_strdup (past);
	read_past (self);
}

LrgFastened *
lrg_fastening_component_get_fastened (LrgFasteningComponent *self)
{
	g_return_val_if_fail (LRG_IS_FASTENING_COMPONENT (self), NULL);
	return self->fastened;
}

void
lrg_fastening_component_repair (LrgFasteningComponent *self)
{
	g_return_if_fail (LRG_IS_FASTENING_COMPONENT (self));
	drop_joint (self);
	g_clear_object (&self->fastened);
	g_clear_pointer (&self->past, g_free);
	memset (self->slid, 0, sizeof self->slid);
	self->crept = 0.0;
	self->off = self->failed = FALSE;
}

static const gchar *
lrg_fastening_component_get_save_id (LrgSaveable *saveable)
{
	LrgFasteningComponent *self = (LrgFasteningComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "fastening", &self->save_id);
}

static gboolean
lrg_fastening_component_save (LrgSaveable     *saveable,
                              LrgSaveContext  *context,
                              GError         **error)
{
	LrgFasteningComponent *self = (LrgFasteningComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	return TRUE;
}

static gboolean
lrg_fastening_component_load (LrgSaveable     *saveable,
                              LrgSaveContext  *context,
                              GError         **error)
{
	LrgFasteningComponent *self = (LrgFasteningComponent *) saveable;

	(void) error;
	g_free (self->past);
	self->past = g_strdup (lrg_save_context_read_string (context, "past", NULL));
	/* it was saved before it had borne anything: it is new */
	if (self->past == NULL)
		lrg_fastening_component_repair (self);
	read_past (self);
	return TRUE;
}

static void
lrg_fastening_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_fastening_component_get_save_id;
	iface->save = lrg_fastening_component_save;
	iface->load = lrg_fastening_component_load;
}

static void
lrg_fastening_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LAW: g_value_set_string (value, self->law); break;
	case PROP_FILE_PATH: g_value_set_string (value, self->path); break;
	case PROP_NEAR_MATERIAL: g_value_set_string (value, self->near_name); break;
	case PROP_FAR_MATERIAL: g_value_set_string (value, self->far_name); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->guid); break;
	case PROP_ANCHOR_X: g_value_set_float (value, self->anchor[0]); break;
	case PROP_ANCHOR_Y: g_value_set_float (value, self->anchor[1]); break;
	case PROP_ANCHOR_Z: g_value_set_float (value, self->anchor[2]); break;
	case PROP_AXIS_X: g_value_set_float (value, self->axis[0]); break;
	case PROP_AXIS_Y: g_value_set_float (value, self->axis[1]); break;
	case PROP_AXIS_Z: g_value_set_float (value, self->axis[2]); break;
	case PROP_COLUMNS: g_value_set_uint (value, self->columns); break;
	case PROP_ROWS: g_value_set_uint (value, self->rows); break;
	case PROP_WIDTH: g_value_set_float (value, self->width); break;
	case PROP_HEIGHT: g_value_set_float (value, self->height); break;
	case PROP_NEAR_THICKNESS: g_value_set_float (value, self->near_thickness); break;
	case PROP_FAR_THICKNESS: g_value_set_float (value, self->far_thickness); break;
	case PROP_DIAMETER: g_value_set_float (value, self->diameter); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_QUALITY: g_value_set_float (value, self->quality); break;
	case PROP_HOLE: g_value_set_float (value, self->hole); break;
	case PROP_EDGE_DISTANCE: g_value_set_float (value, self->edge); break;
	case PROP_END_DISTANCE: g_value_set_float (value, self->end); break;
	case PROP_GRAIN_NEAR: g_value_set_float (value, self->grain_near); break;
	case PROP_GRAIN_FAR: g_value_set_float (value, self->grain_far); break;
	case PROP_INTO_END: g_value_set_boolean (value, self->into_end); break;
	case PROP_TIME_SCALE: g_value_set_float (value, self->time_scale); break;
	case PROP_SOUNDS: g_value_set_boolean (value, self->sounds); break;
	case PROP_LOAD: g_value_set_float (value, self->fastened != NULL ? (gfloat) lrg_fastened_get_load (self->fastened) : 0.0f); break;
	case PROP_LEFT: g_value_set_uint (value, self->fastened != NULL ? lrg_fastened_get_left (self->fastened) : 0); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fastening_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_LAW: g_free (self->law); self->law = g_value_dup_string (value); break;
	case PROP_FILE_PATH: g_free (self->path); self->path = g_value_dup_string (value); break;
	case PROP_NEAR_MATERIAL: g_free (self->near_name); self->near_name = g_value_dup_string (value); break;
	case PROP_FAR_MATERIAL: g_free (self->far_name); self->far_name = g_value_dup_string (value); break;
	case PROP_TARGET_GUID: g_free (self->guid); self->guid = g_value_dup_string (value); break;
	case PROP_ANCHOR_X: self->anchor[0] = g_value_get_float (value); break;
	case PROP_ANCHOR_Y: self->anchor[1] = g_value_get_float (value); break;
	case PROP_ANCHOR_Z: self->anchor[2] = g_value_get_float (value); break;
	case PROP_AXIS_X: self->axis[0] = g_value_get_float (value); break;
	case PROP_AXIS_Y: self->axis[1] = g_value_get_float (value); break;
	case PROP_AXIS_Z: self->axis[2] = g_value_get_float (value); break;
	case PROP_COLUMNS: self->columns = g_value_get_uint (value); break;
	case PROP_ROWS: self->rows = g_value_get_uint (value); break;
	case PROP_WIDTH: self->width = g_value_get_float (value); break;
	case PROP_HEIGHT: self->height = g_value_get_float (value); break;
	case PROP_NEAR_THICKNESS: self->near_thickness = g_value_get_float (value); break;
	case PROP_FAR_THICKNESS: self->far_thickness = g_value_get_float (value); break;
	case PROP_DIAMETER: self->diameter = g_value_get_float (value); break;
	case PROP_LENGTH: self->length = g_value_get_float (value); break;
	case PROP_QUALITY: self->quality = g_value_get_float (value); break;
	case PROP_HOLE: self->hole = g_value_get_float (value); break;
	case PROP_EDGE_DISTANCE: self->edge = g_value_get_float (value); break;
	case PROP_END_DISTANCE: self->end = g_value_get_float (value); break;
	case PROP_GRAIN_NEAR: self->grain_near = g_value_get_float (value); break;
	case PROP_GRAIN_FAR: self->grain_far = g_value_get_float (value); break;
	case PROP_INTO_END: self->into_end = g_value_get_boolean (value); break;
	case PROP_TIME_SCALE: self->time_scale = g_value_get_float (value); break;
	case PROP_SOUNDS: self->sounds = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_SOUNDS || prop_id == PROP_TIME_SCALE)
		return;
	/* another joint than before */
	if (prop_id == PROP_TARGET_GUID)
		_lrg_make_forget_target (&self->bodies);
	if (self->fastened != NULL || self->failed)
		lrg_fastening_component_repair (self);
}

static void
lrg_fastening_component_finalize (GObject *object)
{
	LrgFasteningComponent *self = LRG_FASTENING_COMPONENT (object);

	drop_joint (self);
	_lrg_make_forget_target (&self->bodies);
	g_clear_object (&self->fastened);
	lrg_stuff_free (self->near);
	lrg_stuff_free (self->far);
	g_clear_object (&self->kind);
	g_free (self->law);
	g_free (self->path);
	g_free (self->near_name);
	g_free (self->far_name);
	g_free (self->guid);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_fastening_component_parent_class)->finalize (object);
}

static void
lrg_fastening_component_class_init (LrgFasteningComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_fastening_component_finalize;
	object_class->get_property = lrg_fastening_component_get_property;
	object_class->set_property = lrg_fastening_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_fastening_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_fastening_component_world_exited;

	/**
	 * LrgFasteningComponent:law:
	 *
	 * What holds: nail, screw, bolt, rivet, weld, glue, mortar, seam, knot, ice, or a
	 * law of the game.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LAW] = g_param_spec_string ("law", NULL, "A law", "nail", flags);

	/**
	 * LrgFasteningComponent:file-path:
	 *
	 * A file with law, sizes and material of the joint; it wins over #LrgFasteningComponent:law.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FILE_PATH] = g_param_spec_string ("file-path", NULL, "A .fastening.yaml", NULL, flags);

	/**
	 * LrgFasteningComponent:near-material:
	 *
	 * The name of what its own entity is made of, a material or a list of layers
	 * (lrg_stuff_find()).  Empty: what its #LrgWeightComponent says.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NEAR_MATERIAL] = g_param_spec_string ("near-material", NULL, "What its entity is made of", NULL, flags);

	/**
	 * LrgFasteningComponent:far-material:
	 *
	 * The name of what the target is made of; empty as #LrgFasteningComponent:near-material.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FAR_MATERIAL] = g_param_spec_string ("far-material", NULL, "What the target is made of", NULL, flags);

	/**
	 * LrgFasteningComponent:target-guid:
	 *
	 * The other entity; empty for the level itself.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The other entity", NULL, flags);

	/**
	 * LrgFasteningComponent:anchor-x:
	 *
	 * The middle of the joint in the space of its entity, x in metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ANCHOR_X] = g_param_spec_float ("anchor-x", NULL, "Middle, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgFasteningComponent:anchor-y:
	 *
	 * The middle of the joint, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ANCHOR_Y] = g_param_spec_float ("anchor-y", NULL, "Middle, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgFasteningComponent:anchor-z:
	 *
	 * The middle of the joint, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ANCHOR_Z] = g_param_spec_float ("anchor-z", NULL, "Middle, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgFasteningComponent:axis-x:
	 *
	 * The way nails are driven, from its entity to the target, x.
	 *
	 * Since: 0.38
	 */
	properties[PROP_AXIS_X] = g_param_spec_float ("axis-x", NULL, "From near to far, x", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:axis-y:
	 *
	 * The way nails are driven, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_AXIS_Y] = g_param_spec_float ("axis-y", NULL, "From near to far, y", -1.0f, 1.0f, -1.0f, flags);

	/**
	 * LrgFasteningComponent:axis-z:
	 *
	 * The way nails are driven, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_AXIS_Z] = g_param_spec_float ("axis-z", NULL, "From near to far, z", -1.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:columns:
	 *
	 * How many nails, or patches of glue or weld, one beside the other.
	 *
	 * Since: 0.38
	 */
	properties[PROP_COLUMNS] = g_param_spec_uint ("columns", NULL, "Columns", 1, 256, 2, flags);

	/**
	 * LrgFasteningComponent:rows:
	 *
	 * How many rows of them.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ROWS] = g_param_spec_uint ("rows", NULL, "Rows", 1, 256, 2, flags);

	/**
	 * LrgFasteningComponent:width:
	 *
	 * Metres of the face, along the columns.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "Metres", 0.0001f, 1000.0f, 0.1f, flags);

	/**
	 * LrgFasteningComponent:height:
	 *
	 * Metres of the face, along the rows.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HEIGHT] = g_param_spec_float ("height", NULL, "Metres", 0.0001f, 1000.0f, 0.1f, flags);

	/**
	 * LrgFasteningComponent:near-thickness:
	 *
	 * Metres of what lies under the heads.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NEAR_THICKNESS] = g_param_spec_float ("near-thickness", NULL, "Metres", 0.0f, 100.0f, 0.02f, flags);

	/**
	 * LrgFasteningComponent:far-thickness:
	 *
	 * Metres of what they go into.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FAR_THICKNESS] = g_param_spec_float ("far-thickness", NULL, "Metres", 0.0f, 100.0f, 0.05f, flags);

	/**
	 * LrgFasteningComponent:diameter:
	 *
	 * Metres of nail, bolt or thread, 0 for what is usual or in the file.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DIAMETER] = g_param_spec_float ("diameter", NULL, "Metres, 0: usual", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:length:
	 *
	 * Metres of nail or screw, 0 for what is usual or in the file.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "Metres, 0: usual", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:quality:
	 *
	 * 1 for good work; what it holds goes with it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_QUALITY] = g_param_spec_float ("quality", NULL, "Workmanship", 0.0f, 10.0f, 1.0f, flags);

	/**
	 * LrgFasteningComponent:hole:
	 *
	 * Metres across of the hole a bolt sits in, 0 for one that fits.  In a larger one the two
	 * parts go to and fro before it bears.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HOLE] = g_param_spec_float ("hole", NULL, "Metres, 0: it fits", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:edge-distance:
	 *
	 * Metres from the outermost nails to the nearest edge of the wood they pull towards, 0 for
	 * far enough.  Nails too near split it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_EDGE_DISTANCE] = g_param_spec_float ("edge-distance", NULL, "Metres, 0: far", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:end-distance:
	 *
	 * Metres from the outermost nails to the end of the board, 0 for far enough.
	 *
	 * Since: 0.38
	 */
	properties[PROP_END_DISTANCE] = g_param_spec_float ("end-distance", NULL, "Metres, 0: far", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:grain-near:
	 *
	 * Degrees between the grain of its entity and the columns.
	 *
	 * Since: 0.38
	 */
	properties[PROP_GRAIN_NEAR] = g_param_spec_float ("grain-near", NULL, "Degrees", -360.0f, 360.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:grain-far:
	 *
	 * Degrees between the grain of the target and the columns.
	 *
	 * Since: 0.38
	 */
	properties[PROP_GRAIN_FAR] = g_param_spec_float ("grain-far", NULL, "Degrees", -360.0f, 360.0f, 0.0f, flags);

	/**
	 * LrgFasteningComponent:into-end:
	 *
	 * Whether nails go into the end of a board, along its grain.
	 *
	 * Since: 0.38
	 */
	properties[PROP_INTO_END] = g_param_spec_boolean ("into-end", NULL, "Into the end of a board", FALSE, flags);

	/**
	 * LrgFasteningComponent:time-scale:
	 *
	 * How much faster than the clock loads that stay wear it out.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TIME_SCALE] = g_param_spec_float ("time-scale", NULL, "How fast it ages", 0.0f, 1e9f, 1.0f, flags);

	/**
	 * LrgFasteningComponent:sounds:
	 *
	 * Whether it creaks and cracks.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Is heard", TRUE, flags);

	/**
	 * LrgFasteningComponent:load:
	 *
	 * The share of its strength that is used.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "Share of its strength", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgFasteningComponent:left:
	 *
	 * How many of its nails or patches hold.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LEFT] = g_param_spec_uint ("left", NULL, "How many hold", 0, G_MAXUINT, 0, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgFasteningComponent::gave:
	 * @self: an #LrgFasteningComponent
	 * @count: how many nails or patches let go in this step
	 *
	 * Some of it let go.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_GAVE] = g_signal_new ("gave", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);

	/**
	 * LrgFasteningComponent::broken:
	 * @self: an #LrgFasteningComponent
	 *
	 * The last of it let go: the two are apart.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_BROKEN] = g_signal_new ("broken", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_fastening_component_init (LrgFasteningComponent *self)
{
	self->law = g_strdup ("nail");
	self->axis[1] = -1.0f;
	self->columns = self->rows = 2;
	self->width = self->height = 0.1f;
	self->near_thickness = 0.02f;
	self->far_thickness = 0.05f;
	self->quality = 1.0f;
	self->time_scale = 1.0f;
	self->sounds = TRUE;
}
