/* lrg-gait-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Only what is seen of an animal: nothing here goes into a saved game or a match.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-gait-private.h"
#include "../person/lrg-person-component-private.h"
#include "../physics/lrg-dynamics.h"
#include "../substance/lrg-wound-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-creature-component.h"
#include "lrg-gait-component.h"
#include "lrg-life-land-private.h"

#define SLOPE       0.25f    /* m over which the land is taken to be flat */
#define UP          1.0f     /* of its own height: from there it looks for the ground */
#define DOWN        2.0f
#define SMALLEST    0.3f     /* m, of both */
#define FALLS_IN    0.7f     /* s until it has no strength any more */
#define SOUND       0.7      /* healthier than that it does not limp */

struct _LrgGaitComponent
{
	LrgComponent        parent_instance;

	LrgPersonComponent *person;      /* weak: whose bones it moves */
	LrgGait            *gait;
	LrgRig             *rig;         /* that of the gait */
	gfloat              tall;        /* m */

	LrgGaitPosture      posture;
	gfloat              limp[LRG_GAIT_FEET];
	gboolean            falls;
	guint               mask;

	LrgWoundComponent  *wound;       /* weak */
	gulong              hit_id;
	gint                hurt;        /* the leg that was hit last, or -1 */
	gboolean            was_dead;
	gboolean            seen;        /* it has been posed once */
};

G_DEFINE_FINAL_TYPE (LrgGaitComponent, lrg_gait_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_POSTURE,
	PROP_LIMP_FRONT_LEFT,
	PROP_LIMP_FRONT_RIGHT,
	PROP_LIMP_BACK_LEFT,
	PROP_LIMP_BACK_RIGHT,
	PROP_FALLS,
	PROP_GROUND_MASK,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ==========================================================================
 * Ground
 * ========================================================================== */

/* What is under a foot, but no other animal and not its own body. */
static gboolean
find_ground (const gfloat *at,
             gfloat       *out_height,
             gfloat       *out_normal,
             gpointer      user_data)
{
	LrgGaitComponent *self = user_data;
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	const gfloat      up = MAX (UP * self->tall, SMALLEST);
	gfloat            far = up + MAX (DOWN * self->tall, SMALLEST);
	gfloat            from[3] = { at[0], at[1] + up, at[2] };
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	guint             own = G_MAXUINT;
	guint             round;
	gfloat            land = 0.0f;
	const gboolean    has_land = world != NULL && _lrg_life_land_height (world, at[0], at[2], &land) && land <= from[1] && land >= from[1] - far;

	for (round = 0; round < 4 && physics != NULL; round++)
	{
		LrgEntity3D *what;
		LrgRayHit    hit;

		if (!lrg_dynamics_world_raycast (physics, from, down, far, self->mask, own, &hit))
			break;
		what = lrg_world3d_find_body_entity (world, hit.body);
		if (what == NULL || (what != lrg_component_get_entity (LRG_COMPONENT (self)) && lrg_entity3d_get_component (what, LRG_TYPE_CREATURE_COMPONENT) == NULL))
		{
			*out_height = from[1] - hit.fraction;
			out_normal[0] = hit.normal[0];
			out_normal[1] = hit.normal[1];
			out_normal[2] = hit.normal[2];
			if (has_land && land > *out_height)
				break;
			return hit.normal[1] > 0.0f;
		}
		/* through its back, and on */
		own = hit.body;
		from[1] -= hit.fraction;
		far -= hit.fraction;
	}
	if (!has_land)
		return FALSE;
	*out_height = land;
	/* its slope over the breadth of a hoof print or two */
	{
		gfloat east = land;
		gfloat south = land;
		gfloat length;

		(void) _lrg_life_land_height (world, at[0] + SLOPE, at[2], &east);
		(void) _lrg_life_land_height (world, at[0], at[2] + SLOPE, &south);
		out_normal[0] = (land - east) / SLOPE;
		out_normal[1] = 1.0f;
		out_normal[2] = (land - south) / SLOPE;
		length = sqrtf (out_normal[0] * out_normal[0] + 1.0f + out_normal[2] * out_normal[2]);
		out_normal[0] /= length;
		out_normal[1] /= length;
		out_normal[2] /= length;
	}
	return TRUE;
}

/* ==========================================================================
 * As it lives
 * ========================================================================== */

/* The leg that is the nearest to where it was hit limps from now on. */
static void
on_hit (LrgWoundComponent   *wound,
        const LrgWoundTrack *track,
        guint                seed,
        gpointer             user_data)
{
	LrgGaitComponent *self = user_data;
	gfloat            least = G_MAXFLOAT;
	guint             i;
	guint             k;

	(void) wound;
	(void) seed;
	if (self->gait == NULL)
		return;
	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		gfloat foot[3];
		gfloat far = 0.0f;

		(void) lrg_gait_get_foot (self->gait, i, foot);
		for (k = 0; k < 3; k += 2)
			far += (foot[k] - track->entry[k]) * (foot[k] - track->entry[k]);
		if (far < least)
		{
			least = far;
			self->hurt = (gint) i;
		}
	}
}

static LrgGaitPosture
posture_of (const LrgLifeReading *life)
{
	if (!life->alive)
		return LRG_GAIT_POSTURE_DEAD;
	switch (life->action)
	{
	case LRG_LIFE_ACTION_EAT:
	case LRG_LIFE_ACTION_DRINK:
		return life->busy ? LRG_GAIT_POSTURE_GRAZE : LRG_GAIT_POSTURE_UP;
	case LRG_LIFE_ACTION_SLEEP:
		return life->busy ? LRG_GAIT_POSTURE_SLEEP : LRG_GAIT_POSTURE_UP;
	case LRG_LIFE_ACTION_SHELTER:
	case LRG_LIFE_ACTION_HIDE:
		return life->busy ? LRG_GAIT_POSTURE_LIE : LRG_GAIT_POSTURE_UP;
	case LRG_LIFE_ACTION_WATCH:
	case LRG_LIFE_ACTION_FLEE:
		return LRG_GAIT_POSTURE_WATCH;
	default:
		return LRG_GAIT_POSTURE_UP;
	}
}

/* Poses the bones of the person beside it. */
static void
pose (LrgPersonComponent *person,
      LrgRig             *rig,
      const LrgBonePose  *root,
      gfloat              scale,
      gfloat              delta,
      LrgBonePose        *local,
      gpointer            user_data)
{
	LrgGaitComponent *self = user_data;
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent     *creature = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT) : NULL;
	LrgGaitPosture    posture = self->posture;
	gfloat            limp[LRG_GAIT_FEET];
	LrgLifeReading    life;
	gboolean          lives;
	guint             i;

	if (self->rig != rig)
	{
		g_autoptr(GError) error = NULL;
		gfloat            low[3] = { 0.0f, 0.0f, 0.0f };

		g_clear_object (&self->gait);
		g_set_object (&self->rig, rig);
		self->seen = FALSE;
		self->gait = lrg_gait_new (rig, &error);
		if (self->gait == NULL)
			g_warning ("LrgGaitComponent: %s", error->message);
		else
		{
			lrg_gait_set_ground (self->gait, find_ground, self, NULL);
			(void) lrg_gait_get_bone (self->gait, "chest", low);
			self->tall = MAX (low[1], 0.01f);
		}
	}
	/* one that is shrunk to nothing has no feet to set down */
	if (self->gait == NULL || !(scale > 0.0f) || !isfinite (scale))
		return;
	self->tall *= scale / MAX (lrg_gait_get_scale (self->gait), 1e-6f);
	lrg_gait_set_scale (self->gait, scale);

	memcpy (limp, self->limp, sizeof limp);
	lives = creature != NULL && lrg_creature_component_read (LRG_CREATURE_COMPONENT (creature), &life);
	if (lives)
	{
		if (posture == LRG_GAIT_POSTURE_UP)
			posture = posture_of (&life);
		/* which leg it is that hurts nobody has said when nothing hit it */
		if (life.alive && life.health < SOUND)
		{
			const guint leg = self->hurt >= 0 ? (guint) self->hurt : lrg_creature_component_get_id (LRG_CREATURE_COMPONENT (creature)) % LRG_GAIT_FEET;

			limp[leg] = MAX (limp[leg], (gfloat) ((SOUND - life.health) / SOUND));
		}
	}
	for (i = 0; i < LRG_GAIT_FEET; i++)
		lrg_gait_set_limp (self->gait, i, limp[i]);
	if (posture == LRG_GAIT_POSTURE_DEAD)
	{
		LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));
		gfloat      height;
		gfloat      normal[3];
		gfloat      strength;

		/* physics has it from here on, if there is a ground to fall on */
		g_object_get (person, "strength", &strength, NULL);
		if (self->falls && scale == 1.0f && world != NULL && lrg_world3d_get_physics (world) != NULL
		    && (strength < 1.0f || find_ground (&root->position_x, &height, normal, self)))
		{
			g_object_set (person, "strength", self->seen ? MAX (strength - delta / FALLS_IN, 0.0f) : 0.0f, NULL);
			/* one that was dead before anybody looked lies there */
			if (self->seen)
				posture = LRG_GAIT_POSTURE_UP;
		}
		self->was_dead = TRUE;
	}
	else if (self->was_dead)
	{
		g_object_set (person, "strength", 1.0f, NULL);
		self->was_dead = FALSE;
	}
	lrg_gait_set_posture (self->gait, posture);
	lrg_gait_step (self->gait, &root->position_x, &root->rotation_x, delta);
	memcpy (local, _lrg_gait_get_pose (self->gait), lrg_rig_get_n_bones (rig) * sizeof (LrgBonePose));
	self->seen = TRUE;
}

/* ==========================================================================
 * Beside others
 * ========================================================================== */

static void
let_go (LrgGaitComponent *self)
{
	if (self->person != NULL)
	{
		_lrg_person_component_set_poser (self->person, NULL, NULL);
		if (self->was_dead)
			g_object_set (self->person, "strength", 1.0f, NULL);
		g_clear_weak_pointer (&self->person);
	}
	if (self->wound != NULL)
	{
		g_clear_signal_handler (&self->hit_id, self->wound);
		g_clear_weak_pointer (&self->wound);
	}
	self->hit_id = 0;
	self->hurt = -1;
	self->was_dead = FALSE;
	g_clear_object (&self->gait);
	g_clear_object (&self->rig);
}

static void
look_around (LrgGaitComponent *self,
             LrgEntity3D      *entity)
{
	LrgComponent *person = lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);
	LrgComponent *wound = lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT);

	if (person != (LrgComponent *) self->person)
	{
		let_go (self);
		g_set_weak_pointer (&self->person, (LrgPersonComponent *) person);
		if (person != NULL)
			_lrg_person_component_set_poser (self->person, pose, self);
	}
	if (wound != (LrgComponent *) self->wound)
	{
		if (self->wound != NULL)
			g_clear_signal_handler (&self->hit_id, self->wound);
		self->hit_id = 0;
		g_set_weak_pointer (&self->wound, (LrgWoundComponent *) wound);
		if (wound != NULL)
			self->hit_id = g_signal_connect (wound, "hit", G_CALLBACK (on_hit), self);
	}
}

static void
lrg_gait_component_update (LrgComponent *component,
                           gfloat        delta)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	(void) delta;
	if (entity != NULL)
		look_around (LRG_GAIT_COMPONENT (component), entity);
}

static void
lrg_gait_component_attached_entity (LrgComponent *component,
                                    LrgEntity3D  *entity)
{
	look_around (LRG_GAIT_COMPONENT (component), entity);
}

static void
lrg_gait_component_detached_entity (LrgComponent *component,
                                    LrgEntity3D  *entity)
{
	(void) entity;
	let_go (LRG_GAIT_COMPONENT (component));
}

LrgGaitComponent *
lrg_gait_component_new (void)
{
	return g_object_new (LRG_TYPE_GAIT_COMPONENT, NULL);
}

LrgGait *
lrg_gait_component_get_gait (LrgGaitComponent *self)
{
	g_return_val_if_fail (LRG_IS_GAIT_COMPONENT (self), NULL);
	return self->gait;
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

static void
lrg_gait_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgGaitComponent *self = LRG_GAIT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_POSTURE:
		g_value_set_enum (value, self->posture);
		break;
	case PROP_LIMP_FRONT_LEFT:
	case PROP_LIMP_FRONT_RIGHT:
	case PROP_LIMP_BACK_LEFT:
	case PROP_LIMP_BACK_RIGHT:
		g_value_set_float (value, self->limp[prop_id - PROP_LIMP_FRONT_LEFT]);
		break;
	case PROP_FALLS:
		g_value_set_boolean (value, self->falls);
		break;
	case PROP_GROUND_MASK:
		g_value_set_uint (value, self->mask);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gait_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgGaitComponent *self = LRG_GAIT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_POSTURE:
		self->posture = g_value_get_enum (value);
		break;
	case PROP_LIMP_FRONT_LEFT:
	case PROP_LIMP_FRONT_RIGHT:
	case PROP_LIMP_BACK_LEFT:
	case PROP_LIMP_BACK_RIGHT:
		self->limp[prop_id - PROP_LIMP_FRONT_LEFT] = g_value_get_float (value);
		break;
	case PROP_FALLS:
		self->falls = g_value_get_boolean (value);
		break;
	case PROP_GROUND_MASK:
		self->mask = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gait_component_dispose (GObject *object)
{
	let_go (LRG_GAIT_COMPONENT (object));
	G_OBJECT_CLASS (lrg_gait_component_parent_class)->dispose (object);
}

static void
lrg_gait_component_class_init (LrgGaitComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_gait_component_get_property;
	object_class->set_property = lrg_gait_component_set_property;
	object_class->dispose = lrg_gait_component_dispose;
	component_class->update = lrg_gait_component_update;
	component_class->attached_entity = lrg_gait_component_attached_entity;
	component_class->detached_entity = lrg_gait_component_detached_entity;

	/**
	 * LrgGaitComponent:posture:
	 *
	 * What it does while it stands.  With %LRG_GAIT_POSTURE_UP a `creature3d` beside it says so.
	 *
	 * Since: 0.43
	 */
	props[PROP_POSTURE] = g_param_spec_enum ("posture", NULL, "What it does while it stands", LRG_TYPE_GAIT_POSTURE, LRG_GAIT_POSTURE_UP, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:limp-front-left:
	 *
	 * 0 for a sound leg, 1 for one that it does not stand on.
	 *
	 * Since: 0.43
	 */
	props[PROP_LIMP_FRONT_LEFT] = g_param_spec_float ("limp-front-left", NULL, "How much it limps on this leg", 0.0f, 1.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:limp-front-right:
	 *
	 * The same for the right front leg.
	 *
	 * Since: 0.43
	 */
	props[PROP_LIMP_FRONT_RIGHT] = g_param_spec_float ("limp-front-right", NULL, "How much it limps on this leg", 0.0f, 1.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:limp-back-left:
	 *
	 * The same for the left back leg.
	 *
	 * Since: 0.43
	 */
	props[PROP_LIMP_BACK_LEFT] = g_param_spec_float ("limp-back-left", NULL, "How much it limps on this leg", 0.0f, 1.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:limp-back-right:
	 *
	 * The same for the right back leg.
	 *
	 * Since: 0.43
	 */
	props[PROP_LIMP_BACK_RIGHT] = g_param_spec_float ("limp-back-right", NULL, "How much it limps on this leg", 0.0f, 1.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:falls:
	 *
	 * Whether physics has the body of a dead one.  Without, or without physics, or when its
	 * entity makes it larger or smaller, it lies down on its side.  The bodies are in the
	 * physics world of the level: switch it off in a match that has to be the same everywhere.
	 *
	 * Since: 0.43
	 */
	props[PROP_FALLS] = g_param_spec_boolean ("falls", NULL, "Whether physics has it when it is dead", TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgGaitComponent:ground-mask:
	 *
	 * The layers of physics that it stands on.
	 *
	 * Since: 0.43
	 */
	props[PROP_GROUND_MASK] = g_param_spec_uint ("ground-mask", NULL, "The layers that it stands on", 0, G_MAXUINT32, G_MAXUINT32, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_gait_component_init (LrgGaitComponent *self)
{
	self->falls = TRUE;
	self->mask = G_MAXUINT32;
	self->hurt = -1;
	self->tall = 1.0f;
}
