/* lrg-living-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../animation/lrg-bone-pose-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../substance/lrg-touch.h"
#include "../substance/lrg-weight-component.h"
#include "../substance/lrg-weight-settings-private.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-living-component.h"
#include "lrg-living-component-private.h"
#include "lrg-person-component-private.h"

#define PART "living"

/* s ahead that somebody is ready for what comes at them, and m around them that is looked at */
#define AHEAD (0.10f)
#define AROUND (1.6f)
/* s they stand quietly before the animation has them again, and s that takes */
#define CALM (0.9f)
#define BACK (0.45f)

struct _LrgLivingComponent
{
	LrgComponent parent_instance;

	/* settings */
	gfloat   strength;
	gfloat   female;
	gfloat   drama;                /* less than 0: as the part says */
	gfloat   load;
	gfloat   load_back;
	gboolean always;
	gboolean rises;

	LrgWorld3D         *world;
	LrgPersonComponent *person;    /* weak */
	guint64             generation;
	gboolean            on;
	gfloat              factor;
	gfloat              settings[12];

	LrgLivingBody      *body;      /* nullable: the animation has them */
	LrgRagdoll         *ragdoll;
	LrgSkeleton        *seen;
	LrgSkeleton        *wanted;
	LrgBonePose         root;
	LrgComponent       *upright;   /* the rigid body they walk about in, off meanwhile */
	gfloat              calm;
	gfloat              slick;     /* s that the soles still hold as badly as when they slipped */
	gfloat              shown;     /* 0 .. 1: how much of what is seen is physics' */
	LrgBonePose        *last;      /* the pose they were given back in */
	LrgBonePose         last_root;
	guint               n_bones;
	gboolean            failed;
};

G_DEFINE_FINAL_TYPE (LrgLivingComponent, lrg_living_component, LRG_TYPE_COMPONENT)

enum { SAYS_DRAMA, SAYS_REACTION, SAYS_HELP, SAYS_TIRES, SAYS_CINEMATIC, SAYS_RISES, SAYS_RISE_HELP, SAYS_GRIP, SAYS_TONE_TIME, SAYS_TISSUE, SAYS_SWAY, SAYS_BUILD };

static const struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	const gchar *meaning;
} constants[] = {
	[SAYS_DRAMA] = { "drama", "1", 1.0, "what they do themselves when they are hit: 0 of stone, 2 for the stage; a behaviour, no physics (guess)" },
	[SAYS_REACTION] = { "reaction", "s", 0.09, "until something unexpected is felt; muscles began after 0.073 to 0.110 (Horak and Nashner 1986)" },
	[SAYS_HELP] = { "help", "N m", 0.0, "that hold the hips upright out of nowhere, for an easier game" },
	[SAYS_TIRES] = { "tires", "1", 1.0, "whether muscles get tired (Frey-Law, Looft, Heitsman 2012)" },
	[SAYS_CINEMATIC] = { "cinematic", "1", 1.0, "times the momentum of a bullet; more than 1 is for films: nobody is thrown back in life (Karger and Kneubuehl 1996)" },
	[SAYS_RISES] = { "rises", "1", 1.0, "whether who lies gets up again" },
	[SAYS_RISE_HELP] = { "rise-help", "1", 0.3, "force from nowhere while somebody gets up, at most this share of their weight; 0 for muscles alone (fitted)" },
	[SAYS_GRIP] = { "grip", "1", 1.0, "times a person's grip that hands hold on to a rail or an edge with when somebody stumbles or gets up; 0: they do not" },
	[SAYS_TONE_TIME] = { "tone-time", "s", 0.2, "in which muscles let go when nothing steers them any more; no measurement was found: a guess by how long falls last (0.087 at least, PMC7884370); 0: at once" },
	[SAYS_TISSUE] = { "tissue", "1", 1.0, "times what tendons, ligaments and slack muscles pull back with in the joints of who is limp (Silder 2007, McGill 1994; shoulders and what goes aside are guesses); 0: nothing does" },
	[SAYS_SWAY] = { "sway", "1", 1.0, "times how much somebody who stands sways (fitted to force plates, Santos and Duarte 2016); 0: like a statue, who may sleep" },
	[SAYS_BUILD] = { "build", "1", 1.0, "whether their parts are as heavy and as thick as height and weight say (Matrangola 2008, Chambers 2010) and muscles as strong as what is no fat; 0: all are a mean body made heavier" }
};

enum
{
	PROP_0,
	PROP_STRENGTH,
	PROP_FEMALE,
	PROP_DRAMA,
	PROP_LOAD,
	PROP_LOAD_BACK,
	PROP_ALWAYS,
	PROP_RISES,
	PROP_STATE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_CHANGED,
	SIGNAL_STEPPED,
	SIGNAL_LANDED,
	SIGNAL_LET_GO,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
learn_to_live (void)
{
	static gsize done = 0;

	if (g_once_init_enter (&done))
	{
		guint i;

		lrg_substance_part_register (PART, "people brace, stumble, catch themselves and get up; the factor is how strong they are");
		for (i = 0; i < G_N_ELEMENTS (constants); i++)
			lrg_substance_part_register_setting (PART, constants[i].name, constants[i].unit, constants[i].real, constants[i].meaning);
		g_once_init_leave (&done, 1);
	}
}

/* what the switch says; whether it is on */
static gboolean
ask (LrgLivingComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint64 now = lrg_substance_parts_get_generation ();
	guint         i;

	if (entity == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	if (now != self->generation)
	{
		self->generation = now;
		self->on = lrg_substance_part_is_on (G_OBJECT (entity), PART);
		self->factor = (gfloat) lrg_substance_part_get_factor (G_OBJECT (entity), PART);
		for (i = 0; i < G_N_ELEMENTS (constants); i++)
			self->settings[i] = (gfloat) lrg_substance_part_get_setting (G_OBJECT (entity), PART, constants[i].name);
	}
	return self->on;
}

static void
into_skeleton (LrgSkeleton       *skeleton,
               const LrgBonePose *local,
               guint              n)
{
	guint i;

	for (i = 0; i < n; i++)
		lrg_bone_set_local_pose (lrg_skeleton_get_bone (skeleton, (gint) i), &local[i]);
	lrg_skeleton_calculate_world_poses (skeleton);
}

/* ==========================================================================
 * To physics and back
 * ========================================================================== */

static void
body_changed (LrgLivingBody      *body,
              LrgLivingState      state,
              LrgLivingComponent *self)
{
	(void) body;
	self->calm = 0.0f;
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0, state);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_STATE]);
}

static void
body_stepped (LrgLivingBody      *body,
              guint               foot,
              gfloat              force,
              LrgLivingComponent *self)
{
	(void) body;
	g_signal_emit (self, signals[SIGNAL_STEPPED], 0, foot, force);
}

static void
body_landed (LrgLivingBody      *body,
             gfloat              speed,
             LrgLivingComponent *self)
{
	(void) body;
	g_signal_emit (self, signals[SIGNAL_LANDED], 0, speed);
}

static void
forget_touches (LrgLivingComponent *self)
{
	LrgDynamicsWorld *physics = lrg_ragdoll_get_world (self->ragdoll);
	guint             i;

	for (i = 0; i < lrg_ragdoll_get_part_count (self->ragdoll); i++)
		lrg_touches_set_body (lrg_touches_get (physics), lrg_ragdoll_get_body (self->ragdoll, i), NULL, 0.0);
}

static void
drop_body (LrgLivingComponent *self)
{
	if (self->body != NULL)
		g_signal_handlers_disconnect_by_data (self->body, self);
	g_clear_object (&self->body);
	if (self->ragdoll != NULL && lrg_ragdoll_get_world (self->ragdoll) != NULL)
	{
		forget_touches (self);
		lrg_ragdoll_remove_from_world (self->ragdoll);
	}
	g_clear_object (&self->ragdoll);
	g_clear_object (&self->seen);
	g_clear_object (&self->wanted);
	if (self->upright != NULL && lrg_component_get_entity (self->upright) == lrg_component_get_entity (LRG_COMPONENT (self)))
		lrg_component_set_enabled (self->upright, TRUE);
	g_clear_object (&self->upright);
}

static void taken (LrgPersonComponent *person, LrgBonePose *local, LrgBonePose *root, gfloat delta, gpointer data);

static void
let_go (LrgLivingComponent *self)
{
	drop_body (self);
	if (self->person != NULL)
	{
		_lrg_person_component_set_taken (self->person, NULL, NULL);
		g_object_remove_weak_pointer (G_OBJECT (self->person), (gpointer *) &self->person);
		self->person = NULL;
	}
	self->shown = 0.0f;
	self->slick = 0.0f;
	g_clear_pointer (&self->last, g_free);
}

/* whether what hangs on them says where: at their own origin, between the feet, it does not */
static gboolean
has_place (LrgEntity3D *child)
{
	gfloat at[3];

	lrg_entity3d_get_position (child, at);
	return at[0] * at[0] + at[1] * at[1] + at[2] * at[2] > 0.0025f;
}

/* kg of what they carry on the back: said here, and what hangs on them, has a weight and does
 * not say where */
static gfloat
get_load (LrgLivingComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gdouble      sum = self->load;
	guint        i;

	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		LrgComponent *weight = lrg_entity3d_get_component (lrg_entity3d_get_child (entity, i), LRG_TYPE_WEIGHT_COMPONENT);

		if (weight != NULL && lrg_component_get_enabled (weight) && !(self->settings[SAYS_BUILD] > 0.0f && has_place (lrg_entity3d_get_child (entity, i))))
			sum += MAX (lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (weight)), 0.0);
	}
	return (gfloat) MIN (sum, 1000.0);
}

/* on the back, at the height of the chest: heavier, and the balance point behind */
static void
put_on_load (LrgLivingComponent *self,
             LrgDynamicsWorld   *physics,
             gfloat              load)
{
	const gint   part = lrg_physics_asset_find_part (lrg_ragdoll_get_asset (self->ragdoll), "chest");
	const guint  body = part >= 0 ? lrg_ragdoll_get_body (self->ragdoll, (guint) part) : G_MAXUINT;
	const gfloat back = self->load_back;
	gfloat       own[3];
	gfloat       inertia[9] = { 0.0f };
	gfloat       center[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       mass;
	gfloat       spread;
	g_autoptr(GError) error = NULL;

	if (!(load > 0.0f) || part < 0 || !lrg_dynamics_world_get_inertia (physics, body, own, NULL))
		return;
	mass = lrg_physics_asset_get_part (lrg_ragdoll_get_asset (self->ragdoll), (guint) part)->mass;
	/* two lumps, one of them a bag of some 40 cm */
	center[0] = -back * load / (mass + load);
	spread = back * back * mass * load / (mass + load) + 0.025f * load;
	inertia[0] = own[0] + 0.025f * load;
	inertia[4] = own[1] + spread;
	inertia[8] = own[2] + spread;
	if (!lrg_dynamics_world_change_mass (physics, body, LRG_DYNAMICS_MASS_JOINS, mass + load, center, inertia, NULL, &error))
		g_warning ("living3d: the load stays off: %s", error->message);
}

/* A helmet, armour, a sack on the shoulder, something held up: where it is, on the part that is
 * nearest.  It goes with that part from then on. */
static void
put_on_things (LrgLivingComponent *self,
               LrgDynamicsWorld   *physics)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint  n = lrg_ragdoll_get_part_count (self->ragdoll);
	guint        i;
	guint        p;
	guint        k;

	for (i = 0; self->settings[SAYS_BUILD] > 0.0f && i < lrg_entity3d_get_n_children (entity); i++)
	{
		LrgEntity3D      *child = lrg_entity3d_get_child (entity, i);
		LrgComponent     *weight = lrg_entity3d_get_component (child, LRG_TYPE_WEIGHT_COMPONENT);
		const gfloat      load = weight != NULL && lrg_component_get_enabled (weight) ? (gfloat) CLAMP (lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (weight)), 0.0, 1000.0) : 0.0f;
		g_autoptr(GError) error = NULL;
		LrgSolverBody     body;
		gfloat            at[3];
		gfloat            m[16];
		gfloat            own[3];
		gfloat            center[3];
		gfloat            off[3];
		gfloat            inertia[9];
		gfloat            nearest = G_MAXFLOAT;
		gfloat            mass;
		gfloat            both;
		gfloat            far;
		guint             id = LRG_PHYSICS_NO_BODY;

		/* what is a body of its own hangs on them by its own weight */
		if (!(load > 0.0f) || !has_place (child) || lrg_entity3d_get_component (child, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL)
			continue;
		lrg_entity3d_get_world_position (child, at);
		for (p = 0; p < n; p++)
		{
			const guint  candidate = lrg_ragdoll_get_body (self->ragdoll, p);
			LrgSolverBody it;
			gfloat        d = 0.0f;

			if (!lrg_dynamics_world_get_solver_body (physics, candidate, &it, NULL))
				continue;
			for (k = 0; k < 3; k++)
				d += (at[k] - it.position[k]) * (at[k] - it.position[k]);
			if (d < nearest)
			{
				nearest = d;
				id = candidate;
			}
		}
		if (id == LRG_PHYSICS_NO_BODY || !lrg_dynamics_world_get_solver_body (physics, id, &body, NULL) || !(body.inv_mass > 0.0f)
		    || !lrg_dynamics_world_get_transform (physics, id, m, NULL) || !lrg_dynamics_world_get_inertia (physics, id, own, NULL))
			continue;
		mass = 1.0f / body.inv_mass;
		both = mass * load / (mass + load);
		far = 0.0f;
		for (k = 0; k < 3; k++)
		{
			/* from the balance point it has to the thing, in the axes of the part */
			off[k] = (at[0] - body.position[0]) * m[4 * k] + (at[1] - body.position[1]) * m[4 * k + 1] + (at[2] - body.position[2]) * m[4 * k + 2];
			center[k] = body.com_local[k] + off[k] * load / (mass + load);
			far += off[k] * off[k];
		}
		for (k = 0; k < 9; k++)
			inertia[k] = (k % 4 == 0 ? own[k / 4] + both * far + 0.01f * load : 0.0f) - both * off[k / 3] * off[k % 3];
		if (!lrg_dynamics_world_change_mass (physics, id, LRG_DYNAMICS_MASS_JOINS, mass + load, center, inertia, NULL, &error))
			g_warning ("living3d: something carried weighs nothing: %s", error->message);
	}
}

/* What they touch with: soles of rubber, bare hands, and cloth.  The friction on a floor that says
 * what it is made of is then that of the pair in the library; on others as before.
 *
 * A sole does not throw them back up, as the library's rubber alone would, with 0.83 of the
 * speed: what springs in a leg are its joints and muscles, which are worked out.  That it is
 * nothing at all is an assumption.  A bounce typed in for the floor counts. */
static void
tell_touches (LrgLivingComponent *self,
              LrgDynamicsWorld   *physics)
{
	g_autoptr(LrgLayers) soles = lrg_layers_new_from_text ("rubber 10 mm", NULL);
	g_autoptr(LrgLayers) hands = lrg_layers_new_from_text ("skin 2 mm", NULL);
	g_autoptr(LrgLayers) cloth = lrg_layers_new_from_text ("cotton 1 mm", NULL);
	LrgPhysicsAsset     *asset = lrg_ragdoll_get_asset (self->ragdoll);
	guint                i;

	for (i = 0; i < lrg_ragdoll_get_part_count (self->ragdoll); i++)
	{
		LrgBodySegment segment = LRG_BODY_SEGMENT_TRUNK;
		LrgLayers     *layers;

		(void) lrg_body_segment_from_bone (lrg_physics_asset_get_part (asset, i)->bone, &segment);
		layers = segment == LRG_BODY_SEGMENT_FOOT ? soles : segment == LRG_BODY_SEGMENT_HAND ? hands : cloth;

		if (layers != NULL)
			(void) lrg_touches_set_body_layers (lrg_touches_get (physics), lrg_ragdoll_get_body (self->ragdoll, i), layers, 293.15, 0.0, 0.0);
		if (segment == LRG_BODY_SEGMENT_FOOT)
			_lrg_touches_set_body_typed (lrg_touches_get (physics), lrg_ragdoll_get_body (self->ragdoll, i), NAN, 0.0f);
	}
}

/* the body they walk about in would stand in the middle of them */
static void
hold_upright (LrgLivingComponent *self,
              LrgEntity3D        *entity)
{
	LrgComponent *body = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	if (self->upright == NULL && body != NULL && lrg_component_get_enabled (body))
	{
		self->upright = g_object_ref (body);
		lrg_component_set_enabled (body, FALSE);
	}
}

static gboolean
take (LrgLivingComponent *self)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	LrgEntity3D               *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgDynamicsWorld          *physics = self->world != NULL ? lrg_world3d_get_physics (self->world) : NULL;
	LrgPersonComponent        *person;
	const LrgBonePose         *local;
	LrgRig                    *rig;
	gfloat                     velocity[3];
	gfloat                     body_mass = 75.0f;
	LrgBodyBuild               build;

	if (self->body != NULL)
		return TRUE;
	if (self->failed || physics == NULL || entity == NULL || !ask (self))
		return FALSE;
	person = (LrgPersonComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);
	if (person == NULL || lrg_person_component_is_seated (person))
		return FALSE;
	rig = _lrg_person_component_peek (person, &local, &self->root, velocity);
	if (rig == NULL)
		return FALSE;
	{
		gfloat scale[3];

		lrg_entity3d_get_scale (entity, scale);
		if (fabsf (scale[0] - 1.0f) + fabsf (scale[1] - 1.0f) + fabsf (scale[2] - 1.0f) > 1e-4f)
		{
			self->failed = TRUE;
			g_warning ("living3d: bodies of physics have no scale; use a rig of that size");
			return FALSE;
		}
	}
	g_object_get (person, "body-mass", &body_mass, NULL);
	if (self->settings[SAYS_BUILD] > 0.0f)
	{
		g_autoptr(LrgAnatomy) anatomy = lrg_anatomy_new ();
		gfloat                belly;
		gfloat                hips;
		gfloat                shoulders;
		gfloat                muscle;

		/* as tall as flesh has them */
		(void) lrg_anatomy_fit (anatomy, rig);
		(void) lrg_body_build_init (&build, lrg_anatomy_get_height (anatomy), body_mass, self->female);
		g_object_get (person, "belly", &belly, "hips", &hips, "shoulders", &shoulders, "muscle", &muscle, NULL);
		build.belly = belly;
		build.hips = hips;
		build.shoulders = shoulders;
		build.muscle = muscle;
		asset = lrg_physics_asset_new_for_build (rig, &build, &error);
	}
	else
		asset = lrg_physics_asset_new_for_person (rig, body_mass, self->female, &error);
	if (asset != NULL)
	{
		self->n_bones = lrg_rig_get_n_bones (rig);
		self->seen = lrg_rig_create_skeleton (rig);
		self->wanted = lrg_rig_create_skeleton (rig);
		into_skeleton (self->seen, local, self->n_bones);
		self->ragdoll = lrg_ragdoll_new (asset, self->seen, &error);
	}
	if (self->ragdoll != NULL)
	{
		lrg_ragdoll_set_root_transform (self->ragdoll, &self->root);
		if (lrg_ragdoll_add_to_world (self->ragdoll, physics, &error))
		{
			lrg_ragdoll_set_linear_velocity (self->ragdoll, velocity);
			self->body = lrg_living_body_new (self->ragdoll, &error);
		}
	}
	if (self->body == NULL)
	{
		self->failed = TRUE;
		g_warning ("living3d: nobody lives here: %s", error != NULL ? error->message : "?");
		drop_body (self);
		return FALSE;
	}
	tell_touches (self, physics);
	put_on_load (self, physics, get_load (self));
	put_on_things (self, physics);
	g_object_set (self->body, "female", self->female, NULL);
	if (self->settings[SAYS_BUILD] > 0.0f)
		g_object_set (self->body, "body-mass", (gfloat) lrg_body_build_get_muscle_mass (&build), NULL);
	g_signal_connect (self->body, "changed", G_CALLBACK (body_changed), self);
	g_signal_connect (self->body, "stepped", G_CALLBACK (body_stepped), self);
	g_signal_connect (self->body, "landed", G_CALLBACK (body_landed), self);
	hold_upright (self, entity);
	if (self->person != person)
	{
		if (self->person != NULL)
			g_object_remove_weak_pointer (G_OBJECT (self->person), (gpointer *) &self->person);
		self->person = person;
		g_object_add_weak_pointer (G_OBJECT (person), (gpointer *) &self->person);
	}
	_lrg_person_component_set_taken (person, taken, self);
	self->shown = 1.0f;
	self->calm = 0.0f;
	return TRUE;
}

/* they stand again: the entity goes to where they are, and the animation goes on there */
static void
give_back (LrgLivingComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gint   hips = lrg_physics_asset_find_part (lrg_ragdoll_get_asset (self->ragdoll), "hips");
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f };
	LrgBonePose  at = self->root;
	gfloat       center[3];
	gfloat       capture[3];
	gfloat       q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat       heading;
	guint        i;

	lrg_ragdoll_write_pose (self->ragdoll);
	g_free (self->last);
	self->last = g_new (LrgBonePose, self->n_bones);
	for (i = 0; i < self->n_bones; i++)
		self->last[i] = *lrg_bone_get_local_pose (lrg_skeleton_get_bone (self->seen, (gint) i));
	self->last_root = self->root;
	(void) lrg_living_body_get_balance (self->body, center, NULL, capture);
	lrg_dynamics_world_get_orientation (lrg_ragdoll_get_world (self->ragdoll), lrg_ragdoll_get_body (self->ragdoll, (guint) MAX (hips, 0)), q, NULL);
	heading = (gfloat) lrg_det_atan2 (-(2.0f * (q[0] * q[2] - q[3] * q[1])) * x[0], (1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2])) * x[0]);
	at.position_x = center[0];
	{
		/* the ground there, not the soles, which sink into it by a centimetre */
		const gfloat down[3] = { 0.0f, -1.5f, 0.0f };
		LrgRayHit    hit;

		lrg_ray_hit_reset (&hit);
		at.position_y = lrg_dynamics_world_raycast (lrg_ragdoll_get_world (self->ragdoll), center, down, 1.0f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit)
		                    ? hit.point[1] : capture[1];
	}
	at.position_z = center[2];
	at.rotation_x = at.rotation_z = 0.0f;
	at.rotation_y = (gfloat) lrg_det_sin (0.5f * heading);
	at.rotation_w = (gfloat) lrg_det_cos (0.5f * heading);
	lrg_entity3d_set_world_position (entity, &at.position_x);
	lrg_entity3d_set_world_rotation (entity, &at.rotation_x);
	if (self->person != NULL)
		_lrg_person_component_settle (self->person);
	self->shown = 1.0f;
	drop_body (self);
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0, LRG_LIVING_STANDS);
}

/* @out = the pose @share of the way from @a to @b */
static void
mix (const LrgBonePose *a,
     const LrgBonePose *b,
     gfloat             share,
     LrgBonePose       *out)
{
	const gfloat *p = &a->rotation_x;
	const gfloat *q = &b->rotation_x;
	const gfloat  sign = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3] < 0.0f ? -1.0f : 1.0f;
	gfloat        r[4];
	gfloat        length = 0.0f;
	guint         k;

	for (k = 0; k < 4; k++)
	{
		r[k] = p[k] * (1.0f - share) + sign * q[k] * share;
		length += r[k] * r[k];
	}
	length = sqrtf (MAX (length, 1e-12f));
	*out = *b;
	out->position_x = a->position_x + (b->position_x - a->position_x) * share;
	out->position_y = a->position_y + (b->position_y - a->position_y) * share;
	out->position_z = a->position_z + (b->position_z - a->position_z) * share;
	out->rotation_x = r[0] / length;
	out->rotation_y = r[1] / length;
	out->rotation_z = r[2] / length;
	out->rotation_w = r[3] / length;
}

/* what is seen of them, each frame */
static void
taken (LrgPersonComponent *person,
       LrgBonePose        *local,
       LrgBonePose        *root,
       gfloat              delta,
       gpointer            data)
{
	LrgLivingComponent *self = data;
	guint               i;

	if (self->body != NULL)
	{
		const LrgLivingState state = lrg_living_body_get_state (self->body);

		/* a person who lay there limp before gives it back only now */
		hold_upright (self, lrg_component_get_entity (LRG_COMPONENT (self)));
		/* arms and back do what the animation does as long as nothing is wrong */
		if (state == LRG_LIVING_STANDS)
		{
			into_skeleton (self->wanted, local, self->n_bones);
			lrg_living_body_set_pose (self->body, self->wanted);
		}
		/* bones without a part stay as the animation has them: fingers, a face */
		into_skeleton (self->seen, local, self->n_bones);
		lrg_ragdoll_write_pose (self->ragdoll);
		for (i = 0; i < self->n_bones; i++)
			local[i] = *lrg_bone_get_local_pose (lrg_skeleton_get_bone (self->seen, (gint) i));
		*root = self->root;
		return;
	}
	self->shown = MAX (self->shown - delta / BACK, 0.0f);
	if (self->shown > 0.0f && self->last != NULL)
	{
		const gfloat share = 1.0f - self->shown * self->shown * (3.0f - 2.0f * self->shown);
		LrgBonePose  before;
		LrgBonePose  inverse;
		LrgBonePose  hips = self->last[0];

		/* the hips were told from where physics began: told from where the entity is now */
		lrg_bone_pose_set_identity (&inverse);
		inverse.rotation_x = -root->rotation_x;
		inverse.rotation_y = -root->rotation_y;
		inverse.rotation_z = -root->rotation_z;
		inverse.rotation_w = root->rotation_w;
		inverse.position_x = -root->position_x;
		inverse.position_y = -root->position_y;
		inverse.position_z = -root->position_z;
		{
			LrgBonePose turn = inverse;
			LrgBonePose shift = inverse;

			turn.position_x = turn.position_y = turn.position_z = 0.0f;
			shift.rotation_x = shift.rotation_y = shift.rotation_z = 0.0f;
			shift.rotation_w = 1.0f;
			lrg_bone_pose_compose_into (&self->last_root, &self->last[0], &hips);
			before = hips;
			lrg_bone_pose_compose_into (&shift, &before, &hips);
			before = hips;
			lrg_bone_pose_compose_into (&turn, &before, &hips);
		}
		mix (&hips, &local[0], share, &local[0]);
		for (i = 1; i < self->n_bones; i++)
			mix (&self->last[i], &local[i], share, &local[i]);
		return;
	}
	g_clear_pointer (&self->last, g_free);
	_lrg_person_component_set_taken (person, NULL, NULL);
}

/* ==========================================================================
 * With the world
 * ========================================================================== */

/* is there anything that will be here in a moment? */
static gboolean
something_comes (LrgLivingComponent *self,
                 LrgDynamicsWorld   *physics)
{
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent     *own = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	const guint       own_id = own != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (own)) : LRG_PHYSICS_NO_BODY;
	g_autoptr(GArray) near = NULL;
	gfloat            at[3];
	gfloat            low[3];
	gfloat            high[3];
	guint             i;
	guint             k;

	lrg_entity3d_get_world_position (entity, at);
	low[0] = at[0] - AROUND;
	low[1] = at[1] - 0.3f;
	low[2] = at[2] - AROUND;
	high[0] = at[0] + AROUND;
	high[1] = at[1] + 1.9f + 0.5f * AROUND;
	high[2] = at[2] + AROUND;
	near = lrg_dynamics_world_overlap_aabb (physics, low, high, G_MAXUINT32);
	for (i = 0; near != NULL && i < near->len; i++)
	{
		const guint         id = g_array_index (near, guint, i);
		LrgDynamicsBodyKind kind;
		LrgSolverBody       body;
		gfloat              a[3];
		gfloat              b[3];
		gfloat              fast = 0.0f;
		gboolean            hits = TRUE;

		if (id == own_id || !lrg_dynamics_world_get_body_kind (physics, id, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC
		    || !lrg_dynamics_world_get_solver_body (physics, id, &body, NULL) || !lrg_dynamics_world_get_body_aabb (physics, id, a, b, NULL))
			continue;
		for (k = 0; k < 3; k++)
			fast += body.linear_velocity[k] * body.linear_velocity[k];
		/* what lies there or is as light as paper is nothing */
		if (fast < 0.09f || (body.inv_mass > 0.0f && sqrtf (fast) / body.inv_mass < 0.4f))
			continue;
		/* its box, along its way, with that of somebody with the arms down */
		for (k = 0; k < 3; k++)
		{
			const gfloat go = body.linear_velocity[k] * AHEAD;
			const gfloat from = MIN (a[k], a[k] + go);
			const gfloat to = MAX (b[k], b[k] + go);
			const gfloat least = k == 1 ? at[1] - 0.05f : at[k] - 0.42f;
			const gfloat most = k == 1 ? at[1] + 1.85f : at[k] + 0.42f;

			hits = hits && to > least && from < most;
		}
		if (hits)
			return TRUE;
	}
	return FALSE;
}

static gboolean
is_well (LrgLivingBody *body)
{
	guint i;

	for (i = 0; i < LRG_LIVING_N_REGIONS; i++)
		if (lrg_living_body_get_region_strength (body, (LrgLivingRegion) i) < 0.9f)
			return FALSE;
	return TRUE;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgLivingComponent *self = LRG_LIVING_COMPONENT (client);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat              strength = 1.0f;
	gfloat              velocity[3];

	if (entity == NULL || !ask (self) || !lrg_entity3d_is_active_in_hierarchy (entity))
	{
		if (self->body != NULL || self->person != NULL)
			let_go (self);
		return;
	}
	if (self->body == NULL)
	{
		LrgComponent *person = lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);

		/* whose strength goes is physics' as well */
		if (person != NULL)
			g_object_get (person, "strength", &strength, NULL);
		if (person == NULL || (!self->always && strength >= 1.0f && !something_comes (self, physics)) || !take (self))
			return;
	}
	if (self->person != NULL)
		g_object_get (self->person, "strength", &strength, NULL);
	g_object_set (self->body, "strength", self->strength * self->factor * strength, "reaction-time", CLAMP (self->settings[SAYS_REACTION], 0.0f, 0.5f), "help",
	              MAX (self->settings[SAYS_HELP], 0.0f), "tires", self->settings[SAYS_TIRES] > 0.0f,
	              "rise-help", CLAMP (self->settings[SAYS_RISE_HELP], 0.0f, 1.0f), "grip",
	              CLAMP (self->settings[SAYS_GRIP], 0.0f, 100.0f), "tone-time", CLAMP (self->settings[SAYS_TONE_TIME], 0.0f, 10.0f), "tissue",
	              CLAMP (self->settings[SAYS_TISSUE], 0.0f, 100.0f), "sway", CLAMP (self->settings[SAYS_SWAY], 0.0f, 10.0f), NULL);
	{
		const gboolean rises = self->rises && self->settings[SAYS_RISES] > 0.0f;
		gboolean       now;

		g_object_get (self->body, "rises", &now, NULL);
		if (now != rises)
			g_object_set (self->body, "rises", rises, NULL);
	}
	/* what they slipped on; then they mind where they put their feet */
	if (self->slick > 0.0f && (self->slick -= dt) <= 0.0f)
		_lrg_living_component_set_grip (self, 0.0f, 0.0f);
	/* standing quietly, whole and strong: the animation can have them */
	if (lrg_living_body_get_state (self->body) == LRG_LIVING_STANDS && lrg_living_body_get_balance (self->body, NULL, velocity, NULL) <= 0.0f
	    && velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2] < 0.01f)
		self->calm += dt;
	else
		self->calm = 0.0f;
	if (!self->always && self->calm > CALM && strength >= 1.0f && is_well (self->body) && !lrg_living_body_is_busy (self->body))
		give_back (self);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	(void) new_physics;
	let_go (LRG_LIVING_COMPONENT (client));
}

static const LrgPhysicsClientClass living_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_living_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgLivingComponent *self = LRG_LIVING_COMPONENT (component);

	self->world = world;
	self->failed = FALSE;
	self->generation = G_MAXUINT64;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &living_client);
}

static void
lrg_living_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgLivingComponent *self = LRG_LIVING_COMPONENT (component);

	let_go (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_living_component_dispose (GObject *object)
{
	let_go (LRG_LIVING_COMPONENT (object));
	G_OBJECT_CLASS (lrg_living_component_parent_class)->dispose (object);
}

static void
lrg_living_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgLivingComponent *self = LRG_LIVING_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_STRENGTH:  g_value_set_float (value, self->strength); break;
	case PROP_FEMALE:    g_value_set_float (value, self->female); break;
	case PROP_DRAMA:     g_value_set_float (value, self->drama); break;
	case PROP_LOAD:      g_value_set_float (value, self->load); break;
	case PROP_LOAD_BACK: g_value_set_float (value, self->load_back); break;
	case PROP_ALWAYS:    g_value_set_boolean (value, self->always); break;
	case PROP_RISES:     g_value_set_boolean (value, self->rises); break;
	case PROP_STATE:     g_value_set_enum (value, self->body != NULL ? lrg_living_body_get_state (self->body) : LRG_LIVING_STANDS); break;
	default:             G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_living_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgLivingComponent *self = LRG_LIVING_COMPONENT (object);

	self->failed = FALSE;
	switch (prop_id)
	{
	case PROP_STRENGTH:  self->strength = g_value_get_float (value); break;
	case PROP_FEMALE:    self->female = g_value_get_float (value); break;
	case PROP_DRAMA:     self->drama = g_value_get_float (value); break;
	case PROP_LOAD:      self->load = g_value_get_float (value); break;
	case PROP_LOAD_BACK: self->load_back = g_value_get_float (value); break;
	case PROP_ALWAYS:    self->always = g_value_get_boolean (value); break;
	case PROP_RISES:     self->rises = g_value_get_boolean (value); break;
	default:             G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_living_component_class_init (LrgLivingComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_living_component_dispose;
	object_class->get_property = lrg_living_component_get_property;
	object_class->set_property = lrg_living_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_living_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_living_component_world_exited;

	/**
	 * LrgLivingComponent:strength:
	 *
	 * Of all their muscles, of what a healthy grown up of that weight and height has;
	 * times the factor of the part "living", and times #LrgPersonComponent:strength, which
	 * the loss of blood takes away.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Share of a healthy person's strength", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgLivingComponent:female:
	 *
	 * 0 for a man's strength and shares of weight, 1 for a woman's.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FEMALE] = g_param_spec_float ("female", NULL, "0: a man's body, 1: a woman's", 0.0f, 1.0f, 0.5f, rw);
	/**
	 * LrgLivingComponent:drama:
	 *
	 * What they do themselves when they are hit: 0 for somebody of stone, 1 for most, 2
	 * for the stage; less than 0 for what the part "living" says.  A behaviour that is
	 * chosen, no physics.
	 *
	 * Since: 0.45
	 */
	properties[PROP_DRAMA] = g_param_spec_float ("drama", NULL, "What they make of a hit (-1: as the level says)", -1.0f, 3.0f, -1.0f, rw);
	/**
	 * LrgLivingComponent:load:
	 *
	 * Kilograms on their back, besides what hangs on the entity and has a weight3d.  It
	 * counts from the next time physics has them.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "kg on their back", 0.0f, 1000.0f, 0.0f, rw);
	/**
	 * LrgLivingComponent:load-back:
	 *
	 * Metres the load sits behind the middle of the chest; less than 0 before it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_LOAD_BACK] = g_param_spec_float ("load-back", NULL, "m the load is behind the chest", -1.0f, 1.0f, 0.2f, rw);
	/**
	 * LrgLivingComponent:always:
	 *
	 * Whether physics has them all the time: for what pushes without touching, wind or a
	 * blast.  They do not walk then.
	 *
	 * Since: 0.45
	 */
	properties[PROP_ALWAYS] = g_param_spec_boolean ("always", NULL, "In physics all the time", FALSE, rw);
	/**
	 * LrgLivingComponent:rises:
	 *
	 * Whether they get up again.
	 *
	 * Since: 0.45
	 */
	properties[PROP_RISES] = g_param_spec_boolean ("rises", NULL, "Gets up again", TRUE, rw);
	/**
	 * LrgLivingComponent:state:
	 *
	 * What they are doing; %LRG_LIVING_STANDS while the animation has them.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STATE] = g_param_spec_enum ("state", NULL, "What they are doing", LRG_TYPE_LIVING_STATE, LRG_LIVING_STANDS, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgLivingComponent::changed:
	 * @self: a #LrgLivingComponent
	 * @state: what they do now
	 *
	 * They step, fall, lie, get up, stand.  It comes from within a step of the physics.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", LRG_TYPE_LIVING_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_LIVING_STATE);
	/**
	 * LrgLivingComponent::stepped:
	 * @self: a #LrgLivingComponent
	 * @foot: 0 for the left one, 1 for the right one
	 * @force: N it came down with
	 *
	 * For the sound of a step.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_STEPPED] = g_signal_new ("stepped", LRG_TYPE_LIVING_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_FLOAT);
	/**
	 * LrgLivingComponent::landed:
	 * @self: a #LrgLivingComponent
	 * @speed: m/s upwards, so less than 0
	 *
	 * Their feet met the ground after a jump or a drop.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_LANDED] = g_signal_new ("landed", LRG_TYPE_LIVING_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);
	/**
	 * LrgLivingComponent::let-go:
	 * @self: a #LrgLivingComponent
	 * @hand: 0 for the left one, 1 for the right one
	 *
	 * A hand holds nothing any more: what it held is the game's to drop.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_LET_GO] = g_signal_new ("let-go", LRG_TYPE_LIVING_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	learn_to_live ();
}

static void
lrg_living_component_init (LrgLivingComponent *self)
{
	self->strength = 1.0f;
	self->female = 0.5f;
	self->drama = -1.0f;
	self->load_back = 0.2f;
	self->rises = TRUE;
	self->factor = 1.0f;
	self->generation = G_MAXUINT64;
}

LrgLivingComponent *
lrg_living_component_new (void)
{
	return g_object_new (LRG_TYPE_LIVING_COMPONENT, NULL);
}

/* ==========================================================================
 * For games
 * ========================================================================== */

LrgLivingBody *
lrg_living_component_get_body (LrgLivingComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), NULL);
	return self->body;
}

void
_lrg_living_component_set_grip (LrgLivingComponent *self,
                                gfloat              grip,
                                gfloat              seconds)
{
	LrgDynamicsWorld *physics = self->ragdoll != NULL ? lrg_ragdoll_get_world (self->ragdoll) : NULL;
	LrgPhysicsAsset  *asset;
	guint             i;

	self->slick = 0.0f;
	if (physics == NULL)
		return;
	asset = lrg_ragdoll_get_asset (self->ragdoll);
	for (i = 0; i < lrg_ragdoll_get_part_count (self->ragdoll); i++)
	{
		LrgBodySegment segment = LRG_BODY_SEGMENT_TRUNK;

		(void) lrg_body_segment_from_bone (lrg_physics_asset_get_part (asset, i)->bone, &segment);
		if (segment == LRG_BODY_SEGMENT_FOOT)
			_lrg_touches_set_body_grip (lrg_touches_get (physics), lrg_ragdoll_get_body (self->ragdoll, i), seconds > 0.0f ? grip : NAN);
	}
	self->slick = MAX (seconds, 0.0f);
}

gboolean
lrg_living_component_wake (LrgLivingComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), FALSE);
	return take (self);
}

/* the bone of the nearest part up the rig */
static const gchar *
part_near (LrgLivingComponent *self,
           gint                bone)
{
	LrgPhysicsAsset  *asset = lrg_ragdoll_get_asset (self->ragdoll);
	LrgRig           *rig;
	const LrgRigBone *bones;
	const LrgBonePose *local;
	LrgBonePose       root;
	gfloat            v[3];
	guint             n = 0;

	rig = self->person != NULL ? _lrg_person_component_peek (self->person, &local, &root, v) : NULL;
	if (rig == NULL)
		return NULL;
	bones = _lrg_rig_get_bones (rig, &n);
	while (bone >= 0 && (guint) bone < n)
	{
		if (lrg_physics_asset_find_part (asset, bones[bone].name) >= 0)
			return bones[bone].name;
		bone = bones[bone].parent;
	}
	return NULL;
}

gboolean
lrg_living_component_push (LrgLivingComponent *self,
                           const gchar        *bone,
                           const gfloat       *impulse,
                           const gfloat       *at)
{
	const LrgBonePose *local;
	LrgBonePose        root;
	gfloat             v[3];
	LrgRig            *rig;
	const gchar       *part;

	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), FALSE);
	g_return_val_if_fail (bone != NULL && impulse != NULL, FALSE);
	if (!take (self))
		return FALSE;
	rig = _lrg_person_component_peek (self->person, &local, &root, v);
	part = rig != NULL ? part_near (self, lrg_rig_find_bone (rig, bone)) : NULL;
	return part != NULL && lrg_living_body_push (self->body, part, impulse, at);
}

gboolean
lrg_living_component_strike (LrgLivingComponent  *self,
                             const LrgWoundTrack *track,
                             gdouble              mass,
                             const gfloat        *direction,
                             guint                seed)
{
	const gchar  *part;
	LrgLivingLoss loss;
	gfloat        way[3];
	gfloat        length;
	gdouble       momentum;
	gfloat        drama;
	gboolean      held;
	guint         k;

	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), FALSE);
	g_return_val_if_fail (track != NULL && direction != NULL, FALSE);
	length = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (!(length > 0.0f) || !take (self))
		return FALSE;
	part = part_near (self, track->bone_in);
	if (part == NULL)
		return FALSE;

	/* 1. what stayed of its momentum, where it went in */
	momentum = MAX (mass * track->speed_in - track->mass_out * track->speed_out, 0.0) * self->settings[SAYS_CINEMATIC];
	for (k = 0; k < 3; k++)
		way[k] = direction[k] / length * (gfloat) momentum;
	lrg_living_body_push (self->body, part, way, track->entry);

	/* 2. what does not work any more */
	loss = lrg_living_loss_of_track (track, 0.0);
	lrg_living_body_lose (self->body, loss);
	for (k = 0; k < 2; k++)
		if ((loss & (LRG_LIVING_LOSS_ALL | (k == 0 ? LRG_LIVING_LOSS_ARM_L : LRG_LIVING_LOSS_ARM_R))) != 0)
			g_signal_emit (self, signals[SIGNAL_LET_GO], 0, k);

	/* 3. what they do about it; a vest that holds leaves a blow */
	drama = self->drama >= 0.0f ? self->drama : self->settings[SAYS_DRAMA];
	held = track->outcome == LRG_WOUND_OUTCOME_STOPPED || track->outcome == LRG_WOUND_OUTCOME_BRUISE;
	lrg_living_body_flinch (self->body, part, track->entry, direction, drama * (held ? 0.7f : track->outcome == LRG_WOUND_OUTCOME_GRAZE ? 0.5f : 1.0f), seed);
	return TRUE;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

#define SAVE_FORMAT "(yb(ddddddd)ay)"

GBytes *
lrg_living_component_save (LrgLivingComponent *self)
{
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GBytes)   body = NULL;

	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), NULL);
	body = self->body != NULL ? lrg_living_body_save (self->body) : g_bytes_new_static ("", 0);
	value = g_variant_ref_sink (g_variant_new ("(yb(ddddddd)@ay)", 1, self->body != NULL, (gdouble) self->root.position_x, (gdouble) self->root.position_y,
	                                           (gdouble) self->root.position_z, (gdouble) self->root.rotation_x, (gdouble) self->root.rotation_y,
	                                           (gdouble) self->root.rotation_z, (gdouble) self->root.rotation_w,
	                                           g_variant_new_from_bytes (G_VARIANT_TYPE_BYTESTRING, body, TRUE)));
#if G_BYTE_ORDER == G_BIG_ENDIAN
	{
		g_autoptr(GVariant) little = g_variant_byteswap (value);

		return g_variant_get_data_as_bytes (little);
	}
#else
	return g_variant_get_data_as_bytes (value);
#endif
}

gboolean
lrg_living_component_load (LrgLivingComponent  *self,
                           GBytes              *data,
                           GError             **error)
{
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GVariant) inner = NULL;
	g_autoptr(GBytes)   body = NULL;
	guint8              version;
	gboolean            active;
	gboolean            was_there;
	gdouble             n[7];
	guint               i;

	g_return_val_if_fail (LRG_IS_LIVING_COMPONENT (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	value = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (SAVE_FORMAT), data, FALSE));
#if G_BYTE_ORDER == G_BIG_ENDIAN
	{
		GVariant *own = g_variant_byteswap (value);

		g_variant_unref (value);
		value = own;
	}
#endif
	if (!g_variant_is_normal_form (value))
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_FORMAT, "this is no save of a living3d");
		return FALSE;
	}
	g_variant_get (value, "(yb(ddddddd)@ay)", &version, &active, &n[0], &n[1], &n[2], &n[3], &n[4], &n[5], &n[6], &inner);
	for (i = 0; i < 7; i++)
		if (!isfinite (n[i]) || fabs (n[i]) > 1e7)
			version = 0;
	if (version != 1 || (active && fabs (n[3] * n[3] + n[4] * n[4] + n[5] * n[5] + n[6] * n[6] - 1.0) > 1e-3))
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_FORMAT, "this is no save of a living3d");
		return FALSE;
	}
	if (!active)
	{
		let_go (self);
		return TRUE;
	}
	body = g_variant_get_data_as_bytes (inner);
	was_there = self->body != NULL;
	if (!take (self))
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_STATE, "there is nobody here who could live, or it is switched off");
		return FALSE;
	}
	if (!lrg_living_body_load (self->body, body, error))
	{
		/* it was only taken for that */
		if (!was_there)
			let_go (self);
		return FALSE;
	}
	self->root.position_x = (gfloat) n[0];
	self->root.position_y = (gfloat) n[1];
	self->root.position_z = (gfloat) n[2];
	self->root.rotation_x = (gfloat) n[3];
	self->root.rotation_y = (gfloat) n[4];
	self->root.rotation_z = (gfloat) n[5];
	self->root.rotation_w = (gfloat) n[6];
	lrg_ragdoll_set_root_transform (self->ragdoll, &self->root);
	return TRUE;
}
