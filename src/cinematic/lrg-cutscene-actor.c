/* lrg-cutscene-actor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Taking an entity from the game and giving it back: borrowed properties,
 * AI, navigation, physics, animation, the way to the first pose.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-cutscene-actor-private.h"
#include "lrg-camera-rig-private.h"
#include "lrg-physical-camera.h"
#include "../animation/lrg-anim-graph.h"
#include "../animation/lrg-bone.h"
#include "../animation/lrg-skeleton.h"
#include "../core/lrg-math3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-ai-component.h"
#include "../world3d/components/lrg-camera-component.h"

gfloat
_lrg_cutscene_smooth (gfloat t)
{
	t = CLAMP (t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

/* ==========================================================================
 * Borrowed properties
 * ========================================================================== */

typedef struct
{
	GObject    *object;
	GParamSpec *pspec;
	GValue      old;
	GValue      set;       /* unset for an animated property */
	gboolean    watched;
	gboolean    swapped;   /* put back by _lrg_loans_swap() */
} Loan;

struct _LrgLoans
{
	GArray   *list;
	gboolean  swapped;
};

static void
loan_clear (gpointer data)
{
	Loan *l = data;

	g_value_unset (&l->old);
	if (G_IS_VALUE (&l->set))
		g_value_unset (&l->set);
	g_object_unref (l->object);
}

LrgLoans *
_lrg_loans_new (void)
{
	LrgLoans *self = g_new0 (LrgLoans, 1);

	self->list = g_array_new (FALSE, TRUE, sizeof (Loan));
	g_array_set_clear_func (self->list, loan_clear);
	return self;
}

void
_lrg_loans_free (LrgLoans *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->list);
	g_free (self);
}

static Loan *
loan_find (LrgLoans   *self,
           gpointer    object,
           GParamSpec *pspec)
{
	guint i;

	for (i = 0; i < self->list->len; i++)
	{
		Loan *l = &g_array_index (self->list, Loan, i);

		if (l->object == object && l->pspec == pspec)
			return l;
	}
	return NULL;
}

/* The loan of a property, new or (when @again) as it already was. */
static Loan *
loan_take (LrgLoans    *self,
           gpointer     object,
           const gchar *property,
           gboolean     again)
{
	GParamSpec *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (object), property);
	Loan        loan, *old;

	if (pspec == NULL || (pspec->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE ||
	    (pspec->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
		return NULL;
	old = loan_find (self, object, pspec);
	if (old != NULL)
		return (again && !old->watched) ? old : NULL;
	memset (&loan, 0, sizeof loan);
	loan.object = g_object_ref (object);
	loan.pspec = pspec;
	g_value_init (&loan.old, G_PARAM_SPEC_VALUE_TYPE (pspec));
	g_object_get_property (loan.object, pspec->name, &loan.old);
	g_array_append_val (self->list, loan);
	return &g_array_index (self->list, Loan, self->list->len - 1);
}

/* Reads back what the setter made of the value, to know it again. */
static void
loan_settle (Loan *l)
{
	if (!G_IS_VALUE (&l->set))
		g_value_init (&l->set, G_PARAM_SPEC_VALUE_TYPE (l->pspec));
	g_object_get_property (l->object, l->pspec->name, &l->set);
}

void
_lrg_loans_boolean (LrgLoans    *self,
                    gpointer     object,
                    const gchar *property,
                    gboolean     value)
{
	Loan *l = loan_take (self, object, property, TRUE);

	if (l == NULL)
		return;
	g_object_set (object, property, value, NULL);
	loan_settle (l);
}

void
_lrg_loans_float (LrgLoans    *self,
                  gpointer     object,
                  const gchar *property,
                  gfloat       value)
{
	Loan *l = loan_take (self, object, property, TRUE);

	if (l == NULL)
		return;
	g_object_set (object, property, value, NULL);
	loan_settle (l);
}

void
_lrg_loans_string (LrgLoans    *self,
                   gpointer     object,
                   const gchar *property,
                   const gchar *value)
{
	Loan *l = loan_take (self, object, property, TRUE);

	if (l == NULL)
		return;
	g_object_set (object, property, value, NULL);
	loan_settle (l);
}

void
_lrg_loans_watch (LrgLoans    *self,
                  gpointer     object,
                  const gchar *property)
{
	Loan *l = loan_take (self, object, property, FALSE);

	if (l != NULL)
		l->watched = TRUE;
}

/* Whether the property still is what we set it to. */
static gboolean
loan_untouched (const Loan *l)
{
	GValue   now = G_VALUE_INIT;
	gboolean same;

	g_value_init (&now, G_PARAM_SPEC_VALUE_TYPE (l->pspec));
	g_object_get_property (l->object, l->pspec->name, &now);
	same = g_param_values_cmp (l->pspec, &now, &l->set) == 0;
	g_value_unset (&now);
	return same;
}

void
_lrg_loans_return (LrgLoans *self,
                   gboolean  watched)
{
	guint i;

	if (self->swapped)
		_lrg_loans_swap (self);
	for (i = self->list->len; i-- > 0;)
	{
		Loan *l = &g_array_index (self->list, Loan, i);

		if (l->watched ? watched : loan_untouched (l))
			g_object_set_property (l->object, l->pspec->name, &l->old);
	}
	g_array_set_size (self->list, 0);
}

void
_lrg_loans_swap (LrgLoans *self)
{
	guint i;

	self->swapped = !self->swapped;
	for (i = 0; i < self->list->len; i++)
	{
		Loan *l = &g_array_index (self->list, Loan, i);

		if (l->watched)
			continue;
		/* What the game had changed is the game's, before and after */
		if (self->swapped)
			l->swapped = loan_untouched (l);
		if (l->swapped)
			g_object_set_property (l->object, l->pspec->name, self->swapped ? &l->old : &l->set);
	}
}

void
_lrg_loans_rewind (LrgLoans *self)
{
	guint i;

	for (i = 0; i < self->list->len; i++)
	{
		Loan *l = &g_array_index (self->list, Loan, i);

		if (l->watched)
			g_object_set_property (l->object, l->pspec->name, &l->old);
	}
}

/* ==========================================================================
 * Actors
 * ========================================================================== */

LrgCutsceneActor *
_lrg_cutscene_actor_new (LrgEntity3D *entity,
                         const gchar *binding)
{
	LrgCutsceneActor *self = g_new0 (LrgCutsceneActor, 1);

	self->entity = g_object_ref (entity);
	self->binding = g_strdup (binding);
	self->hold = LRG_CUTSCENE_HOLD_ALL;
	self->loans = _lrg_loans_new ();
	return self;
}

void
_lrg_cutscene_actor_free (LrgCutsceneActor *self)
{
	if (self == NULL)
		return;
	_lrg_loans_free (self->loans);
	g_clear_object (&self->body);
	g_clear_object (&self->agent);
	g_clear_object (&self->animator);
	g_clear_object (&self->model);
	g_clear_pointer (&self->from_pose, g_array_unref);
	g_free (self->authored);
	g_free (self->binding);
	g_object_unref (self->entity);
	g_free (self);
}

static void
place_read (LrgEntity3D *entity,
            ActorPlace  *p)
{
	lrg_entity3d_get_position (entity, p->position);
	lrg_entity3d_get_rotation (entity, p->rotation);
	lrg_entity3d_get_scale (entity, p->scale);
	lrg_entity3d_get_rotation_euler (entity, p->euler);
	p->has_euler = lrg_entity3d_has_authored_euler (entity);
}

static void
place_write (LrgEntity3D      *entity,
             const ActorPlace *p)
{
	lrg_entity3d_set_position (entity, p->position);
	if (p->has_euler)
		lrg_entity3d_set_rotation_euler (entity, p->euler);
	else
		lrg_entity3d_set_rotation (entity, p->rotation);
	lrg_entity3d_set_scale (entity, p->scale);
}

static GArray *
read_pose (LrgSkeleton *skeleton)
{
	guint   n = lrg_skeleton_get_bone_count (skeleton);
	GArray *out = g_array_sized_new (FALSE, TRUE, sizeof (LrgBonePose), n);
	guint   i;

	g_array_set_size (out, n);
	for (i = 0; i < n; i++)
	{
		LrgBone *bone = lrg_skeleton_get_bone (skeleton, (gint) i);

		if (bone != NULL)
			g_array_index (out, LrgBonePose, i) = *lrg_bone_get_local_pose (bone);
	}
	return out;
}

static gpointer
component_of (LrgEntity3D *entity,
              GType        type)
{
	LrgComponent *c = lrg_entity3d_get_component (entity, type);

	return (c != NULL && lrg_component_get_enabled (c)) ? g_object_ref (c) : NULL;
}

static void
take_animation (LrgCutsceneActor *self)
{
	LrgSkeleton *skeleton;

	if (self->animator != NULL || self->model != NULL)
		return;
	self->animator = component_of (self->entity, LRG_TYPE_ANIMATOR_COMPONENT3D);
	skeleton = (self->animator != NULL) ? lrg_animator_component3d_get_skeleton (self->animator) : NULL;
	if (skeleton != NULL)
	{
		self->from_pose = read_pose (skeleton);
		_lrg_loans_boolean (self->loans, self->animator, "enabled", FALSE);
		return;
	}
	g_clear_object (&self->animator);

	self->model = component_of (self->entity, LRG_TYPE_SKINNED_MODEL_COMPONENT);
	if (self->model == NULL)
		return;
	/* A clip asked for since the last update is applied first, or it would
	 * be lost. */
	lrg_component_update (LRG_COMPONENT (self->model), 0.0f);
	if (lrg_skinned_model_component_get_animator (self->model) == NULL)
	{
		g_clear_object (&self->model);
		return;
	}
	self->clip = *lrg_skinned_model_component_get_state (self->model);
	_lrg_loans_boolean (self->loans, self->model, "playing", FALSE);
}

void
_lrg_cutscene_actor_take (LrgCutsceneActor *self,
                          GArray           *controllers)
{
	guint i, j;

	if (!self->taken)
	{
		if ((self->use & ACTOR_CAMERA) != 0)
		{
			LrgPhysicalCamera *lens = lrg_physical_camera_from_entity (self->entity);
			LrgComponent      *camera = lrg_entity3d_get_component (self->entity, LRG_TYPE_CAMERA_COMPONENT);

			/* Rigs write the lens as well as the pose: remember what
			 * they left, then start from what was authored */
			self->authored = _lrg_camera_rig_dup_authored (self->entity);
			place_read (self->entity, &self->place);
			if (lens != NULL)
			{
				_lrg_loans_watch (self->loans, lens, "focal-length");
				_lrg_loans_watch (self->loans, lens, "focus-distance");
			}
			if (camera != NULL)
				_lrg_loans_watch (self->loans, camera, "fov");
			_lrg_camera_rig_unapply (self->entity);
		}
		else
			place_read (self->entity, &self->place);
		self->parent = lrg_entity3d_get_parent (self->entity);
		lrg_entity3d_get_world_position (self->entity, self->from_position);
		lrg_entity3d_get_world_rotation (self->entity, self->from_rotation);
	}
	self->taken = TRUE;

	if ((self->use & (ACTOR_MOVED | ACTOR_POSED)) == 0)
		return;

	if ((self->hold & LRG_CUTSCENE_HOLD_AI) != 0)
	{
		g_autoptr(GPtrArray) all = lrg_entity3d_get_components (self->entity);

		for (i = 0; i < all->len; i++)
		{
			LrgComponent *c = g_ptr_array_index (all, i);
			gboolean      ours = LRG_IS_AI_COMPONENT (c);

			for (j = 0; controllers != NULL && j < controllers->len && !ours; j++)
				ours = g_type_is_a (G_OBJECT_TYPE (c), g_array_index (controllers, GType, j));
			if (ours)
				_lrg_loans_boolean (self->loans, c, "enabled", FALSE);
		}
	}
	if ((self->hold & LRG_CUTSCENE_HOLD_NAVIGATION) != 0 && self->agent == NULL &&
	    (self->agent = component_of (self->entity, LRG_TYPE_NAV_AGENT_COMPONENT)) != NULL)
	{
		self->has_destination = lrg_nav_agent_component_get_destination (self->agent, self->destination);
		_lrg_loans_boolean (self->loans, self->agent, "enabled", FALSE);
		lrg_nav_agent_component_stop (self->agent);
	}
	if ((self->hold & LRG_CUTSCENE_HOLD_PHYSICS) != 0 && (self->use & ACTOR_MOVED) != 0 && self->body == NULL)
	{
		self->body = component_of (self->entity, LRG_TYPE_RIGID_BODY_COMPONENT);
		if (self->body != NULL &&
		    lrg_rigid_body_component_get_body_kind (self->body) != LRG_DYNAMICS_BODY_DYNAMIC)
			g_clear_object (&self->body);
		if (self->body != NULL)
		{
			lrg_rigid_body_component_get_linear_velocity (self->body, self->linear);
			lrg_rigid_body_component_get_angular_velocity (self->body, self->angular);
			lrg_rigid_body_component_set_body_kind (self->body, LRG_DYNAMICS_BODY_KINEMATIC);
		}
	}
	if ((self->hold & LRG_CUTSCENE_HOLD_ANIMATION) != 0 && (self->use & ACTOR_POSED) != 0)
		take_animation (self);
}

/* The crowd's idea of where the entity is. */
static void
warp_agent (LrgCutsceneActor *self)
{
	gfloat p[3], base = 0.0f;

	lrg_entity3d_get_world_position (self->entity, p);
	g_object_get (self->agent, "base-offset", &base, NULL);
	p[1] -= base;
	lrg_nav_agent_warp (lrg_nav_agent_component_get_agent (self->agent), p);
}

LrgCutsceneAfterPose *
_lrg_cutscene_actor_release (LrgCutsceneActor *self,
                             gboolean          in_world,
                             const gfloat     *velocity,
                             gfloat            pose_blend_out)
{
	LrgCutsceneAfterPose *after = NULL;
	gboolean              restore = !self->overwritten &&
	                                (self->handback == LRG_CUTSCENE_HANDBACK_RESTORE ||
	                                 (self->use & ACTOR_CAMERA) != 0);

	if (!self->taken)
		return NULL;
	self->taken = FALSE;

	/* The last pose, while the skeleton still has it */
	if (self->animator != NULL && pose_blend_out > 0.0f && in_world)
	{
		LrgSkeleton *skeleton = lrg_animator_component3d_get_skeleton (self->animator);

		if (skeleton != NULL)
		{
			after = g_new0 (LrgCutsceneAfterPose, 1);
			after->animator = g_object_ref (self->animator);
			after->pose = read_pose (skeleton);
			after->duration = pose_blend_out;
		}
	}
	if (self->model != NULL)
	{
		LrgModelAnimState        state = self->clip;
		const LrgModelAnimState *last = lrg_skinned_model_component_get_state (self->model);

		if (pose_blend_out > 0.0f && last->clip >= 0 && state.clip >= 0)
		{
			state.previous_clip = last->clip;
			state.previous_time = last->time;
			state.previous_loop = FALSE;
			state.fade = 0.0;
			state.fade_duration = (gdouble) pose_blend_out;
		}
		lrg_skinned_model_component_set_state (self->model, &state);
	}

	_lrg_loans_return (self->loans, restore);
	if (restore && in_world && (self->use & (ACTOR_MOVED | ACTOR_CAMERA)) != 0 &&
	    lrg_entity3d_get_parent (self->entity) == self->parent)
		place_write (self->entity, &self->place);
	if ((self->use & ACTOR_CAMERA) != 0)
	{
		LrgCameraComponent *camera =
			(LrgCameraComponent *) lrg_entity3d_get_component (self->entity, LRG_TYPE_CAMERA_COMPONENT);

		_lrg_camera_rig_set_anchor (self->entity, NULL, NULL);
		_lrg_camera_rig_set_authored (self->entity, self->authored);
		if (camera != NULL)
			lrg_camera_component_sync (camera);
	}

	if (self->body != NULL && lrg_rigid_body_component_get_body_kind (self->body) == LRG_DYNAMICS_BODY_KINEMATIC)
	{
		static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };

		lrg_rigid_body_component_set_body_kind (self->body, LRG_DYNAMICS_BODY_DYNAMIC);
		if (restore)
		{
			lrg_rigid_body_component_set_linear_velocity (self->body, self->linear);
			lrg_rigid_body_component_set_angular_velocity (self->body, self->angular);
		}
		else if (!self->overwritten)
		{
			lrg_rigid_body_component_set_linear_velocity (self->body, velocity != NULL ? velocity : zero);
			lrg_rigid_body_component_set_angular_velocity (self->body, zero);
		}
	}
	if (self->agent != NULL)
	{
		if (in_world)
			warp_agent (self);
		if (self->overwritten)
			;   /* it goes where the loaded game sends it */
		else if (self->has_destination)
			lrg_nav_agent_component_set_destination (self->agent, self->destination);
		else
			lrg_nav_agent_component_stop (self->agent);
	}

	/* Ready to be taken again */
	g_clear_object (&self->body);
	g_clear_object (&self->agent);
	g_clear_object (&self->animator);
	g_clear_object (&self->model);
	g_clear_pointer (&self->from_pose, g_array_unref);
	g_clear_pointer (&self->authored, g_free);
	return after;
}

void
_lrg_cutscene_actor_blend (LrgCutsceneActor *self,
                           gfloat            time,
                           gfloat            mark_time,
                           gfloat            pose_time)
{
	if (!self->taken)
		return;

	/* The way to the mark */
	if ((self->use & ACTOR_MOVED) != 0 && (self->use & ACTOR_CAMERA) == 0 &&
	    self->mark != LRG_CUTSCENE_MARK_WARP && time < mark_time)
	{
		gfloat w = _lrg_cutscene_smooth (time / mark_time);
		gfloat p[3], q[4];
		guint  i;

		lrg_entity3d_get_world_position (self->entity, p);
		lrg_entity3d_get_world_rotation (self->entity, q);
		for (i = 0; i < 3; i++)
			p[i] = self->from_position[i] + (p[i] - self->from_position[i]) * w;
		lrg_math3d_quat_slerp (self->from_rotation, q, w, q);
		lrg_entity3d_set_world_position (self->entity, p);
		lrg_entity3d_set_world_rotation (self->entity, q);
	}
	if (self->agent != NULL)
		warp_agent (self);

	/* From the gameplay pose into the first one */
	if (self->animator != NULL)
	{
		LrgSkeleton *skeleton = lrg_animator_component3d_get_skeleton (self->animator);

		if (skeleton != NULL && time < pose_time && self->from_pose != NULL &&
		    self->from_pose->len == lrg_skeleton_get_bone_count (skeleton))
		{
			g_autoptr(GArray) now = read_pose (skeleton);

			lrg_anim_pose_blend ((LrgBonePose *) (gpointer) now->data,
			                     (const LrgBonePose *) (gconstpointer) self->from_pose->data,
			                     1.0f - _lrg_cutscene_smooth (time / pose_time), NULL, now->len);
			lrg_anim_pose_apply (skeleton, (const LrgBonePose *) (gconstpointer) now->data, now->len);
		}
		lrg_animator_component3d_refresh_palette (self->animator);
	}
}

gboolean
_lrg_cutscene_actor_show_clip (LrgCutsceneActor *self,
                               const gchar      *clip,
                               gfloat            clip_time,
                               gfloat            time,
                               gfloat            pose_time)
{
	LrgModelAnimState state;
	gint              index;

	if (!self->taken || self->model == NULL)
		return FALSE;
	index = lrg_model_animator_find_clip (lrg_skinned_model_component_get_animator (self->model), clip);
	if (index < 0)
		return FALSE;
	lrg_model_anim_state_reset (&state);
	state.clip = index;
	state.time = (gdouble) clip_time;
	state.rate = 1.0;
	if (time < pose_time && self->clip.clip >= 0)
	{
		state.previous_clip = self->clip.clip;
		state.previous_time = self->clip.time;
		state.previous_loop = self->clip.loop;
		state.fade = (gdouble) time;
		state.fade_duration = (gdouble) pose_time;
	}
	lrg_skinned_model_component_set_state (self->model, &state);
	return TRUE;
}

void
_lrg_cutscene_actor_rewind (LrgCutsceneActor *self)
{
	if (!self->taken)
		return;
	_lrg_loans_rewind (self->loans);
	if ((self->use & (ACTOR_MOVED | ACTOR_CAMERA)) != 0)
		place_write (self->entity, &self->place);
	if (self->model != NULL)
		lrg_skinned_model_component_set_state (self->model, &self->clip);
	if (self->animator != NULL && self->from_pose != NULL)
	{
		LrgSkeleton *skeleton = lrg_animator_component3d_get_skeleton (self->animator);

		if (skeleton != NULL && lrg_skeleton_get_bone_count (skeleton) == self->from_pose->len)
			lrg_anim_pose_apply (skeleton, (const LrgBonePose *) (gconstpointer) self->from_pose->data,
			                     self->from_pose->len);
		lrg_animator_component3d_refresh_palette (self->animator);
	}
}

/* ==========================================================================
 * Walking to the mark
 * ========================================================================== */

/* On foot, height is the ground's business. */
#define ARRIVED (0.1f)

gboolean
_lrg_cutscene_actor_walk (LrgCutsceneActor *self,
                          LrgWorld3D       *world,
                          gfloat            speed,
                          gfloat            delta)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat              p[3], d[2], q[4], left, step;

	if (!self->taken || !self->walking)
		return TRUE;
	lrg_entity3d_get_world_position (self->entity, p);
	d[0] = self->goal[0] - p[0];
	d[1] = self->goal[2] - p[2];
	left = sqrtf (d[0] * d[0] + d[1] * d[1]);
	if (left <= ARRIVED)
	{
		_lrg_cutscene_actor_stop_walking (self);
		return TRUE;
	}

	if (self->agent != NULL && lrg_world3d_get_navigation (world) != NULL)
	{
		if (!lrg_component_get_enabled (LRG_COMPONENT (self->agent)))
		{
			lrg_component_set_enabled (LRG_COMPONENT (self->agent), TRUE);
			lrg_nav_agent_component_set_destination (self->agent, self->goal);
			return FALSE;
		}
		if (lrg_nav_agent_component_has_arrived (self->agent))
		{
			_lrg_cutscene_actor_stop_walking (self);
			return TRUE;
		}
		return FALSE;
	}

	step = MIN (speed * MAX (delta, 0.0f), left);
	p[0] += d[0] / left * step;
	p[1] += (self->goal[1] - p[1]) * step / left;
	p[2] += d[1] / left * step;
	lrg_entity3d_set_world_position (self->entity, p);
	/* as the navigation mesh agents do: yaw 0 faces +Z */
	lrg_math3d_quat_from_axis_angle (up, atan2f (d[0], d[1]), q);
	lrg_entity3d_set_world_rotation (self->entity, q);
	return FALSE;
}

void
_lrg_cutscene_actor_stop_walking (LrgCutsceneActor *self)
{
	if (!self->walking)
		return;
	self->walking = FALSE;
	if (self->agent != NULL && lrg_component_get_enabled (LRG_COMPONENT (self->agent)))
	{
		lrg_nav_agent_component_stop (self->agent);
		lrg_component_set_enabled (LRG_COMPONENT (self->agent), FALSE);
	}
	/* The rest is blended from here */
	lrg_entity3d_get_world_position (self->entity, self->from_position);
	lrg_entity3d_get_world_rotation (self->entity, self->from_rotation);
}

/* ==========================================================================
 * Save games, and after the cutscene
 * ========================================================================== */

void
_lrg_cutscene_actor_swap (LrgCutsceneActor *self,
                          gboolean          to_game)
{
	gboolean   restore = self->handback == LRG_CUTSCENE_HANDBACK_RESTORE || (self->use & ACTOR_CAMERA) != 0;
	ActorPlace now;

	if (!self->taken)
		return;
	if (to_game && restore)
		_lrg_loans_rewind (self->loans);   /* the next evaluation sets them again */
	_lrg_loans_swap (self->loans);
	if (self->body != NULL)
	{
		lrg_rigid_body_component_set_body_kind (self->body, to_game ? LRG_DYNAMICS_BODY_DYNAMIC
		                                                            : LRG_DYNAMICS_BODY_KINEMATIC);
		if (to_game && restore)
		{
			lrg_rigid_body_component_set_linear_velocity (self->body, self->linear);
			lrg_rigid_body_component_set_angular_velocity (self->body, self->angular);
		}
	}
	if (self->agent != NULL)
	{
		if (to_game && self->has_destination)
			lrg_nav_agent_component_set_destination (self->agent, self->destination);
		else if (!to_game && self->walking && lrg_component_get_enabled (LRG_COMPONENT (self->agent)))
			lrg_nav_agent_component_set_destination (self->agent, self->goal);   /* on to the mark */
		else
			lrg_nav_agent_component_stop (self->agent);
	}
	if (restore && (self->use & (ACTOR_MOVED | ACTOR_CAMERA)) != 0)
	{
		/* place holds the other one of the two each time */
		place_read (self->entity, &now);
		place_write (self->entity, &self->place);
		self->place = now;
	}
}

gboolean
_lrg_cutscene_after_pose_step (LrgCutsceneAfterPose *self,
                               gfloat                delta)
{
	LrgSkeleton       *skeleton = lrg_animator_component3d_get_skeleton (self->animator);
	g_autoptr(GArray)  now = NULL;

	self->time += delta;
	if (!(self->time < self->duration) || skeleton == NULL ||
	    lrg_skeleton_get_bone_count (skeleton) != self->pose->len)
		return FALSE;
	now = read_pose (skeleton);
	lrg_anim_pose_blend ((LrgBonePose *) (gpointer) now->data, (const LrgBonePose *) (gconstpointer) self->pose->data,
	                     1.0f - _lrg_cutscene_smooth (self->time / self->duration), NULL, now->len);
	lrg_anim_pose_apply (skeleton, (const LrgBonePose *) (gconstpointer) now->data, now->len);
	lrg_animator_component3d_refresh_palette (self->animator);
	return TRUE;
}

void
_lrg_cutscene_after_pose_free (gpointer data)
{
	LrgCutsceneAfterPose *self = data;

	g_object_unref (self->animator);
	g_array_unref (self->pose);
	g_free (self);
}
