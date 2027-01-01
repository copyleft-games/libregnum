/* lrg-walker-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The stride goes with the fixed step.  The bones go with the pictures: the animation has
 * said by then how somebody walks, and only their legs and hips are put where the feet are.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../animation/lrg-animation-state-machine.h"
#include "../animation/lrg-animation-state.h"
#include "../animation/lrg-anim-graph.h"
#include "../animation/lrg-blend-tree.h"
#include "../animation/lrg-rig-private.h"
#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-detmath-private.h"
#include "../air/lrg-air-net-private.h"
#include "../air/lrg-air-pulse.h"
#include "../air/lrg-air-sound-bus.h"
#include "../air/lrg-air-sound-component.h"
#include "../ground/lrg-ground-component-private.h"
#include "../ground/lrg-ground-weather.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../life/lrg-life-land-private.h"
#include "../person/lrg-living-component-private.h"
#include "../person/lrg-person-component-private.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-bridge.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-foot-systems-private.h"
#include "lrg-sole-marks-private.h"
#include "../fight/lrg-trail.h"
#include "lrg-walker-component-private.h"

#define LEG       (0.915)   /* m: of somebody without bones to measure */
#define UP        (0.75)    /* legs over the feet: from there it looks down */
#define DOWN      (0.75)    /* and so far below them */
#define ROOM      (293.15)  /* K, where nobody says how warm it is */
#define SLOPE     (0.12f)   /* m over which land is taken to be flat: half a foot */
#define SLICK      (1.5f)    /* s that the floor stays as slick for who fell; then they mind their feet: a guess */
#define ICE_FROM  (0.6)     /* of a film of ice on the ground: from there it is ice */
#define SETTLES   (0.12f)   /* s until the legs are those of the feet, or of the animation again */

typedef struct
{
	gdouble dry;
	gdouble wet;
	gboolean ice;
	LrgFootstepGround sounds;
} Grip;

struct _LrgWalkerComponent
{
	LrgComponent        parent_instance;

	gchar              *footwear;       /* a kind, a name or a file */
	gfloat              mass;
	gfloat              leg;            /* 0: by the bones */
	gfloat              care;
	gfloat              crouch;
	gfloat              load;           /* kg of the mass that are carried */
	gfloat              fitness;
	guint               mask;

	LrgStride          *stride;
	LrgPersonComponent *person;         /* weak */
	GHashTable         *grips;          /* what things are made of -> Grip */
	gboolean            stale;          /* the footwear was changed */
	gboolean            on;
	gboolean            asked;
	guint               said;
	gfloat              share;          /* 0 to 1 of the legs that the feet have */
	gfloat              low;            /* m that the hips are down now */
	gfloat              bent;           /* 0 to 1 of a crouch, as it is seen */
	guint               slips;
	gboolean            fallen;
	gboolean            held;           /* physics has the body: a living3d */
	gboolean            down[2];
	guint               pressed[2];     /* how often a foot has pressed since it was put down */
	gdouble             smeared[2];     /* m that it had slid then */
	LrgGroundComponent *gives;          /* only compared and used within a step */
	LrgFootstepGround   sounds;         /* what was looked at last */
	gboolean            on_sounds;
	gboolean            on_effort;
	LrgEffort          *effort;
	LrgSoleMarks       *marks;
	guint               max_marks;
	GBytes             *saved;
	gchar              *save_id;
	gdouble             dirt[3];        /* the colour of what the soles were in last */
	gdouble             slope;          /* of the ground the way that they go */
	gdouble             terrain;
	LrgFootstep         last;
	guint               n_steps;
};

static void lrg_walker_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_walker_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWalkerComponent, lrg_walker_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_walker_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_walker_component_saveable_init))

enum
{
	PROP_0,
	PROP_FOOTWEAR,
	PROP_MASS,
	PROP_LEG,
	PROP_CARE,
	PROP_CROUCH,
	PROP_LOAD,
	PROP_FITNESS,
	PROP_MAX_MARKS,
	PROP_GROUND_MASK,
	N_PROPS
};

enum
{
	SIGNAL_STEPPED,
	SIGNAL_SLIPPED,
	SIGNAL_FELL,
	N_SIGNALS
};

static GParamSpec *props[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * What is underfoot
 * ========================================================================== */

/* What a material is to a foot: by its name where that says it, else as what strikes it hears
 * it. */
static LrgFootstepGround
find_sounds (LrgSubstance *is)
{
	static const struct { const gchar *word; LrgFootstepGround sounds; } names[] = {
		{ "snow", LRG_FOOTSTEP_GROUND_SNOW }, { "ice", LRG_FOOTSTEP_GROUND_ICE }, { "gravel", LRG_FOOTSTEP_GROUND_GRAVEL }, { "sand", LRG_FOOTSTEP_GROUND_SAND },
		{ "mud", LRG_FOOTSTEP_GROUND_MUD }, { "grass", LRG_FOOTSTEP_GROUND_GRASS }, { "leaves", LRG_FOOTSTEP_GROUND_LEAVES }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		const gchar *at = strstr (lrg_substance_get_name (is), names[i].word);
		const gsize  size = strlen (names[i].word);

		/* sand is no sandstone, and ice no juice */
		if (at != NULL && (at == lrg_substance_get_name (is) || at[-1] == '-') && (at[size] == '\0' || at[size] == '-'))
			return names[i].sounds;
	}
	switch (lrg_substance_get_impact_material (is))
	{
	case LRG_IMPACT_MATERIAL_TILE:
	case LRG_IMPACT_MATERIAL_GLASS:
		return LRG_FOOTSTEP_GROUND_TILE;
	case LRG_IMPACT_MATERIAL_WOOD:
	case LRG_IMPACT_MATERIAL_WOOD_FLOOR:
	case LRG_IMPACT_MATERIAL_GYPSUM:
		return LRG_FOOTSTEP_GROUND_BOARDS;
	case LRG_IMPACT_MATERIAL_METAL:
	case LRG_IMPACT_MATERIAL_BRASS:
	case LRG_IMPACT_MATERIAL_LEAD:
		return LRG_FOOTSTEP_GROUND_METAL;
	case LRG_IMPACT_MATERIAL_SOIL:
		return LRG_FOOTSTEP_GROUND_SOIL;
	case LRG_IMPACT_MATERIAL_CARPET:
	case LRG_IMPACT_MATERIAL_LINOLEUM:
		return LRG_FOOTSTEP_GROUND_CARPET;
	default:
		return LRG_FOOTSTEP_GROUND_STONE;
	}
}

/* How plain rubber holds on what a thing is made of. */
static const Grip *
find_grip (LrgWalkerComponent *self,
           LrgEntity3D        *entity)
{
	g_autoptr(LrgMadeOf)        made = NULL;
	LrgSubstance               *rubber;
	g_autoptr(LrgSubstancePair) pair = NULL;
	LrgSubstanceLibrary        *library;
	Grip                       *grip;
	LrgSubstance               *is;
	const gchar                *text;

	made = entity != NULL ? lrg_made_of_find (entity) : NULL;
	is = made != NULL ? lrg_made_of_get_outside (made) : NULL;
	if (is == NULL)
		return NULL;
	text = lrg_substance_get_name (is);
	grip = g_hash_table_lookup (self->grips, text);
	if (grip != NULL)
		return grip;
	library = lrg_substance_library_get_default ();
	rubber = lrg_substance_library_get (library, "rubber", NULL);
	pair = rubber != NULL ? lrg_substance_library_get_pair (library, rubber, is) : NULL;
	grip = g_new0 (Grip, 1);
	grip->dry = pair != NULL ? lrg_substance_pair_get_friction_at_rest (pair, 0.0, ROOM) : NAN;
	grip->wet = pair != NULL ? lrg_substance_pair_get_friction_at_rest (pair, 1.0, ROOM) : NAN;
	if (!isfinite (grip->dry))
		grip->dry = 0.75;
	if (!isfinite (grip->wet))
		grip->wet = 0.65 * grip->dry;
	grip->ice = g_str_equal (text, "ice");
	grip->sounds = find_sounds (is);
	g_hash_table_insert (self->grips, g_strdup (text), grip);
	return grip;
}

/* ground that gives: its uppermost layer, as wet and as frozen as it is */
static void
find_soil (LrgWalkerComponent *self,
           LrgGroundComponent *gives,
           gdouble             x,
           gdouble             z,
           LrgStrideGround    *ground)
{
	LrgGround     *is = lrg_ground_component_get_ground (gives);
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	static const LrgFootstepGround sounds[] = { LRG_FOOTSTEP_GROUND_SAND, LRG_FOOTSTEP_GROUND_GRAVEL, LRG_FOOTSTEP_GROUND_SOIL, LRG_FOOTSTEP_GROUND_SOIL,
		                                    LRG_FOOTSTEP_GROUND_MUD, LRG_FOOTSTEP_GROUND_SNOW };
	LrgGroundDamp  damp;
	guint          n;

	if (is == NULL)
		return;
	self->gives = gives;
	n = lrg_ground_get_layers (is, x, z, layers);
	ground->water = lrg_ground_get_water (is, x, z);
	if (lrg_ground_get_damp (is, x, z, &damp) && damp.frozen > ICE_FROM)
	{
		self->sounds = LRG_FOOTSTEP_GROUND_ICE;
		ground->ice = TRUE;
		ground->friction = 0.15;
		ground->friction_wet = 0.08;
		return;
	}
	if (n > 0 && lrg_ground_get_soil (is, layers[n - 1u].soil, &ground->soil))
	{
		/* ground3d has the soils that the engine knows, in their order */
		self->sounds = layers[n - 1u].soil < G_N_ELEMENTS (sounds) ? sounds[layers[n - 1u].soil] : LRG_FOOTSTEP_GROUND_SOIL;
		ground->soft = TRUE;
		ground->thickness = layers[n - 1u].thickness;
		ground->under_soft = n > 1u && lrg_ground_get_soil (is, layers[n - 2u].soil, &ground->under);
	}
}

/* Land has a height and no body. */
static gboolean
find_land (LrgWorld3D      *world,
           gdouble          x,
           gdouble          z,
           LrgStrideGround *ground)
{
	gfloat height;
	gfloat east;
	gfloat south;

	if (!_lrg_life_land_height (world, (gfloat) x, (gfloat) z, &height))
		return FALSE;
	east = south = height;
	(void) _lrg_life_land_height (world, (gfloat) x + SLOPE, (gfloat) z, &east);
	(void) _lrg_life_land_height (world, (gfloat) x, (gfloat) z + SLOPE, &south);
	ground->height = (gdouble) height;
	ground->normal[0] = (gdouble) ((height - east) / SLOPE);
	ground->normal[1] = 1.0;
	ground->normal[2] = (gdouble) ((height - south) / SLOPE);
	return TRUE;
}

/* whether @entity is @self's own, or something that hangs on it */
static gboolean
is_own (LrgWalkerComponent *self,
        LrgEntity3D        *entity)
{
	LrgEntity3D *own = lrg_component_get_entity (LRG_COMPONENT (self));

	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
		if (entity == own)
			return TRUE;
	return FALSE;
}

static gboolean
find_ground (gdouble          x,
             gdouble          y,
             gdouble          z,
             LrgStrideGround *ground,
             gpointer         user_data)
{
	LrgWalkerComponent *self = user_data;
	LrgWorld3D         *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld   *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	const gdouble       leg = self->leg > 0.0f ? (gdouble) self->leg : LEG;
	const gfloat        down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat              from[3] = { (gfloat) x, (gfloat) (y + UP * leg), (gfloat) z };
	gfloat              far = (gfloat) ((UP + DOWN) * leg);
	guint               own = G_MAXUINT;
	guint               round;
	gboolean            land;

	if (world == NULL)
		return FALSE;
	land = find_land (world, x, z, ground);
	self->sounds = land ? LRG_FOOTSTEP_GROUND_SOIL : LRG_FOOTSTEP_GROUND_STONE;
	for (round = 0; round < 4u && physics != NULL; round++)
	{
		LrgEntity3D *what;
		LrgComponent *is;
		const Grip  *grip;
		LrgRayHit    hit;
		gdouble      height;

		if (!lrg_dynamics_world_raycast (physics, from, down, far, self->mask, own, &hit))
			break;
		what = lrg_world3d_find_body_entity (world, hit.body);
		if (is_own (self, what))
		{
			own = hit.body;
			from[1] -= hit.fraction;
			far -= hit.fraction;
			continue;
		}
		height = (gdouble) (from[1] - hit.fraction);
		is = what != NULL ? lrg_entity3d_get_component (what, LRG_TYPE_GROUND_COMPONENT) : NULL;
		/* a landscape has no surface where ground takes its place, though it still tells a height */
		if (land && ground->height > height && !(is != NULL && lrg_component_get_enabled (is) && _lrg_ground_component_is_in_landscape (LRG_GROUND_COMPONENT (is))))
			break;
		if (!(hit.normal[1] > 0.0f))
			break;
		ground->height = height;
		ground->normal[0] = (gdouble) hit.normal[0];
		ground->normal[1] = (gdouble) hit.normal[1];
		ground->normal[2] = (gdouble) hit.normal[2];
		self->sounds = LRG_FOOTSTEP_GROUND_STONE;
		if (what == NULL)
			return TRUE;
		if (is != NULL && lrg_component_get_enabled (is))
		{
			find_soil (self, LRG_GROUND_COMPONENT (is), x, z, ground);
			return TRUE;
		}
		grip = find_grip (self, what);
		if (grip != NULL)
		{
			ground->friction = grip->dry;
			ground->friction_wet = grip->wet;
			ground->ice = grip->ice;
			self->sounds = grip->sounds;
		}
		is = lrg_entity3d_get_component (what, LRG_TYPE_DRIVE_SURFACE_COMPONENT);
		if (is != NULL && lrg_component_get_enabled (is))
		{
			/* a road says how it is beside dry asphalt */
			gfloat friction = 1.0f;
			gfloat wetness = 0.0f;
			gfloat water = 0.0f;

			g_object_get (is, "friction", &friction, "wetness", &wetness, "water", &water, NULL);
			if (grip == NULL)
			{
				ground->friction = 0.9 * (gdouble) friction;
				ground->friction_wet = 0.6 * (gdouble) friction;
			}
			ground->water = MAX ((gdouble) water, 0.5e-3 * (gdouble) wetness);
		}
		return TRUE;
	}
	return land;
}

/* ==========================================================================
 * Legs
 * ========================================================================== */

/* the arms swing with the feet: what the graph plays goes to the phase of the stride */
static void
keep_time (LrgWalkerComponent *self,
           LrgPersonComponent *person)
{
	LrgAnimGraph             *graph = lrg_person_component_get_graph (person);
	LrgAnimationStateMachine *machine = graph != NULL ? lrg_anim_graph_get_machine (graph) : NULL;
	LrgAnimationState        *state = machine != NULL ? lrg_animation_state_machine_get_current_state (machine) : NULL;
	LrgBlendTree             *tree = state != NULL ? lrg_animation_state_get_blend_tree (state) : NULL;
	LrgStrideReading          now;

	lrg_stride_read (self->stride, &now);
	if (tree != NULL && now.stride > 0.0)
		lrg_blend_tree_set_normalized_time (tree, (gfloat) now.phase);
}

/* turns the upright onto @normal, and about it by @turn */
static void
find_turn (const gdouble *normal,
           gdouble        turn,
           gfloat        *out)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       to[3] = { (gfloat) normal[0], (gfloat) normal[1], (gfloat) normal[2] };
	const gfloat size = sqrtf (to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
	const gfloat about[4] = { 0.0f, sinf (0.5f * (gfloat) turn), 0.0f, cosf (0.5f * (gfloat) turn) };
	guint        k;

	for (k = 0; k < 3u; k++)
		to[k] /= MAX (size, 1e-6f);
	quat_between (up, to, out);
	quat_mul (out, about, out);
}

/* Puts the legs of @local where the feet are. */
static void
pose_legs (LrgPersonComponent *person,
           LrgRig             *rig,
           const LrgBonePose  *root,
           gfloat              scale,
           gfloat              delta,
           LrgBonePose        *local,
           LrgBonePose        *world,
           gpointer            user_data)
{
	static const gchar *const names[2] = { "foot.L", "foot.R" };
	LrgWalkerComponent *self = user_data;
	LrgStrideReading    now;
	gfloat              back[4];
	gint                hips;
	guint               i;
	guint               k;

	if (self->stride == NULL)
		return;
	self->share = CLAMP (self->share + (self->on && !self->fallen && !lrg_person_component_is_seated (person) ? delta : -delta) / SETTLES, 0.0f, 1.0f);
	if (self->share <= 0.0f || !(scale > 0.0f))
	{
		self->low = 0.0f;
		return;
	}
	lrg_stride_read (self->stride, &now);
	hips = lrg_rig_find_bone (rig, "hips");
	self->bent += (self->crouch - self->bent) * (1.0f - expf (-delta / 0.18f));
	self->low += ((gfloat) now.drop / scale - self->low) * (1.0f - expf (-delta / (fabsf (self->crouch - self->bent) > 0.02f ? 0.18f : 0.08f)));
	if (hips >= 0)
	{
		const gint spine = lrg_rig_find_bone (rig, "spine");

		local[hips].position_y -= self->low * self->share;
		if (spine >= 0 && self->bent > 0.001f)
		{
			/* the body goes forward so that it stays over the feet, and the head up */
			const gint   neck = lrg_rig_find_bone (rig, "neck");
			const gfloat bend[3] = { 0.0f, 0.0f, -34.0f * self->bent * self->share };
			const gfloat back_up[3] = { 0.0f, 0.0f, 28.0f * self->bent * self->share };
			gfloat       q[4];

			quat_from_turn (bend, q);
			quat_mul (q, &local[spine].rotation_x, &local[spine].rotation_x);
			quat_from_turn (back_up, q);
			if (neck >= 0)
				quat_mul (q, &local[neck].rotation_x, &local[neck].rotation_x);
			/* arms hang, whatever the back does */
			for (i = 0; i < 2u; i++)
			{
				const gint   arm = lrg_rig_find_bone (rig, i == 0 ? "upper_arm.L" : "upper_arm.R");
				const gfloat down[3] = { 0.0f, 0.0f, 42.0f * self->bent * self->share };

				quat_from_turn (down, q);
				if (arm >= 0)
					quat_mul (q, &local[arm].rotation_x, &local[arm].rotation_x);
			}
		}
		_lrg_rig_to_world (rig, local, world, (guint) hips);
	}
	quat_conjugate (&root->rotation_x, back);
	for (i = 0; i < 2u; i++)
	{
		const gint        index = _lrg_rig_find_limb (rig, names[i]);
		const LrgRigLimb *limb;
		const gfloat     *ankle;
		LrgStrideFoot     foot;
		gfloat            turn[4];
		gfloat            at[3];
		gfloat            arm[3];
		gfloat            roll;

		if (index < 0)
			continue;
		limb = &g_array_index (rig->limbs, LrgRigLimb, (guint) index);
		if (!limb->is_foot)
			continue;
		(void) lrg_stride_get_foot (self->stride, i, &foot);
		ankle = g_array_index (rig->bones, LrgRigBone, (guint) limb->bones[2]).at;
		/* into the space of the body */
		find_turn (foot.normal, foot.turn, turn);
		quat_mul (back, turn, turn);
		at[0] = (gfloat) foot.at[0] - root->position_x;
		at[1] = (gfloat) (foot.at[1] - foot.sunk) - root->position_y;
		at[2] = (gfloat) foot.at[2] - root->position_z;
		quat_rotate (back, at, at);
		for (k = 0; k < 3u; k++)
			arm[k] = ankle[k] - 0.5f * (limb->heel[k] + limb->ball[k]);
		quat_rotate (turn, arm, arm);
		for (k = 0; k < 3u; k++)
			at[k] = at[k] / scale + arm[k];
		roll = (gfloat) (foot.roll * 180.0 / G_PI);
		_lrg_rig_roll_foot (rig, (guint) index, roll, at, turn);
		_lrg_rig_reach (rig, (guint) index, at, NULL, turn, self->share, local, world);
		if (limb->toes >= 0)
		{
			/* they stay on the ground while the heel is up */
			const gfloat bend[3] = { 0.0f, 0.0f, foot.down ? MAX (roll, 0.0f) : 0.4f * MAX (roll, 0.0f) };
			const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			gfloat       q[4];

			quat_from_turn (bend, q);
			quat_mix (none, q, self->share, &local[limb->toes].rotation_x);
			_lrg_rig_to_world (rig, local, world, (guint) limb->toes);
		}
	}
	keep_time (self, person);
}

/* ==========================================================================
 * Beside others
 * ========================================================================== */

static void
let_go (LrgWalkerComponent *self)
{
	if (self->person != NULL)
	{
		_lrg_person_component_set_feet (self->person, NULL, NULL);
		g_clear_weak_pointer (&self->person);
	}
}

static void
look_around (LrgWalkerComponent *self,
             LrgEntity3D        *entity)
{
	LrgComponent *person = lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT);

	if (person == (LrgComponent *) self->person)
		return;
	let_go (self);
	g_set_weak_pointer (&self->person, (LrgPersonComponent *) person);
	if (person != NULL)
		_lrg_person_component_set_feet (self->person, pose_legs, self);
}

/* "boot" is one that the engine knows, "my-boots" one of a folder, "a/b.footwear.yaml" a file */
static LrgFootwear *
find_footwear (const gchar *text)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(GPtrArray)   folders = NULL;
	g_autofree gchar      *name = NULL;
	GEnumClass            *kinds;
	GEnumValue            *kind;
	LrgFootwear           *shoe;
	guint                  i;

	if (text == NULL || *text == '\0')
		return NULL;
	kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	kind = g_enum_get_value_by_nick (kinds, text);
	g_type_class_unref (kinds);
	if (kind != NULL)
	{
		LrgFootwearSpec spec;

		lrg_footwear_spec_init (&spec, (LrgFootwearKind) kind->value);
		return lrg_footwear_new (&spec, NULL);
	}
	if (strpbrk (text, "./\\") == NULL)
	{
		name = g_strconcat (text, ".footwear.yaml", NULL);
		folders = _lrg_data_folders ("LRG_FOOTWEAR_PATH", "footwear");
		for (i = 0; i < folders->len; i++)
		{
			g_autofree gchar *path = g_build_filename (g_ptr_array_index (folders, i), name, NULL);

			if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
				continue;
			shoe = lrg_footwear_new_from_file (path, &error);
			if (shoe == NULL)
				g_warning ("walker3d: %s", error->message);
			return shoe;
		}
		g_warning ("walker3d: there is no footwear \"%s\"", text);
		return NULL;
	}
	shoe = lrg_footwear_new_from_file (text, &error);
	if (shoe == NULL)
		g_warning ("walker3d: %s", error->message);
	return shoe;
}

void
_lrg_foot_systems_know (void)
{
	lrg_substance_part_register (LRG_FOOT_SYSTEM_FOOTING, "people with a walker3d: feet are planted, slip, sink and leave prints; off: the animation has them");
	lrg_substance_part_set_cost (LRG_FOOT_SYSTEM_FOOTING, "4 us a step for each on a hard floor, 70 on soft ground, and up to 4 ms for a footprint");
	lrg_substance_part_register (LRG_FOOT_SYSTEM_EFFORT, "people with a walker3d: who climbs, runs or carries gets tired; off: never");
	lrg_substance_part_set_cost (LRG_FOOT_SYSTEM_EFFORT, "nothing to speak of");
	lrg_substance_part_register (LRG_FOOT_SYSTEM_FOOTSTEPS, "people with a walker3d: steps sound by sole, ground and force; off: silent, the game plays its own");
	lrg_substance_part_set_cost (LRG_FOOT_SYSTEM_FOOTSTEPS, "1 to 2 ms for each step that is taken");
}

/* where the entity is and how it is turned */
static void
read_entity (LrgEntity3D *entity,
             gdouble     *at,
             gdouble     *turn)
{
	gfloat m[16];

	lrg_entity3d_get_world_matrix (entity, m);
	at[0] = (gdouble) m[12];
	at[1] = (gdouble) m[13];
	at[2] = (gdouble) m[14];
	*turn = lrg_det_atan2 ((gdouble) -m[2], (gdouble) m[0]);
}

/* from the ground to the hip */
static gdouble
measure_leg (LrgWalkerComponent *self,
             LrgEntity3D        *entity)
{
	const LrgBonePose *local;
	LrgBonePose        root;
	gfloat             way[3];
	LrgRig            *rig = self->person != NULL ? _lrg_person_component_peek (self->person, &local, &root, way) : NULL;
	const gint         limb = rig != NULL ? _lrg_rig_find_limb (rig, "foot.L") : -1;
	gfloat             size[3];

	if (self->leg > 0.0f)
		return (gdouble) self->leg;
	if (limb < 0)
		return LEG;
	lrg_entity3d_get_world_scale (entity, size);
	return CLAMP ((gdouble) (g_array_index (rig->bones, LrgRigBone, (guint) g_array_index (rig->limbs, LrgRigLimb, (guint) limb).bones[0]).at[1] * size[1]), 0.2, 3.0);
}

typedef struct
{
	LrgFootwear  *shoe;
	LrgSoleState  state;
	gdouble       out;              /* 1: its outside is on the right */
} Sole;

static gboolean
find_sole (gdouble   along,
           gdouble   aside,
           gdouble  *out_height,
           gpointer  user_data)
{
	const Sole *sole = user_data;

	return lrg_footwear_get_profile (sole->shoe, &sole->state, along, sole->out * aside, out_height);
}

/* A step presses twice: with the heel when the weight comes, and with the ball as it goes.
 * A foot that slides presses all along its way. */
static void
leave_prints (LrgWalkerComponent *self)
{
	static const struct { gdouble part; gdouble tilt; } presses[2] = { { 0.18, 0.05 }, { 0.72, -0.08 } };
	guint i;

	for (i = 0; i < 2u; i++)
	{
		LrgStrideFoot   foot;
		LrgFootwearSpec spec;
		Sole            sole;
		gdouble         tilt = 0.0;

		(void) lrg_stride_get_foot (self->stride, i, &foot);
		if (!foot.down)
		{
			self->pressed[i] = 0;
			self->smeared[i] = 0.0;
			continue;
		}
		if (self->gives == NULL || !(foot.sunk > 0.0))
			continue;
		if (self->pressed[i] < G_N_ELEMENTS (presses) && foot.part >= presses[self->pressed[i]].part)
			tilt = presses[self->pressed[i]++].tilt;
		else if (foot.slid - self->smeared[i] < 0.015)
			continue;
		self->smeared[i] = foot.slid;
		sole.shoe = lrg_stride_get_footwear (self->stride);
		sole.out = i == 0 ? -1.0 : 1.0;
		(void) lrg_stride_get_sole (self->stride, i, &sole.state);
		lrg_footwear_get_spec (sole.shoe, &spec);
		(void) _lrg_ground_component_tread (self->gives, foot.at[0], foot.at[2], 0.5 * spec.length + 0.005, 0.6 * MAX (spec.width, spec.heel_width) + 0.005, -foot.turn, tilt,
		                                    find_sole, &sole, foot.load);
	}
}

/* A sole that is dirty or wet leaves its shape on a hard floor, by what is on it now. */
static void
leave_mark (LrgWalkerComponent    *self,
            guint                  side,
            const LrgStrideFoot   *foot,
            const LrgStrideGround *under,
            const LrgFootwearSpec *spec)
{
	LrgWorld3D  *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgSoleState sole;
	LrgSoleMark  mark;

	if (under->soft)
	{
		LrgGroundRenderer *looks = self->gives != NULL ? _lrg_ground_component_need_renderer (self->gives) : NULL;
		LrgGroundLook      look;
		guint              k;

		/* a server has no picture of it: the kind says how it looks */
		lrg_ground_look_init (&look, self->sounds == LRG_FOOTSTEP_GROUND_MUD ? LRG_GROUND_SOIL_MUD : LRG_GROUND_SOIL_LOAM);
		if (looks != NULL)
			(void) lrg_ground_renderer_get_look (looks, self->sounds == LRG_FOOTSTEP_GROUND_MUD ? LRG_GROUND_SOIL_MUD : LRG_GROUND_SOIL_LOAM, &look);
		if (self->sounds != LRG_FOOTSTEP_GROUND_SNOW)
			for (k = 0; k < 3u; k++)
				self->dirt[k] = (gdouble) (look.color[k] * 0.8f);
		return;
	}
	if (self->max_marks == 0 || under->water > 1e-3)
		return;
	(void) lrg_stride_get_sole (self->stride, side, &sole);
	memset (&mark, 0, sizeof mark);
	mark.side = side;
	memcpy (mark.at, foot->at, sizeof mark.at);
	memcpy (mark.normal, foot->normal, sizeof mark.normal);
	mark.turn = foot->turn;
	mark.length = spec->length;
	mark.width = MAX (spec->width, spec->heel_width);
	mark.mud = sole.mud;
	mark.water = under->ice ? 0.0 : sole.water;
	memcpy (mark.color, self->dirt, sizeof mark.color);
	mark.time = world != NULL ? (gdouble) lrg_world3d_get_fixed_time (world) : 0.0;
	if (self->marks == NULL)
		self->marks = _lrg_sole_marks_new (self->max_marks);
	_lrg_sole_marks_add (self->marks, &mark);
}

/* The step that foot @side makes now: what it will be until the foot is lifted follows from how
 * somebody walks at this moment. */
static void
take_step (LrgWalkerComponent     *self,
           guint                   side,
           const LrgStrideFoot    *foot,
           const LrgStrideReading *now)
{
	LrgWorld3D            *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgStrideGround        under;
	LrgFootwearSpec        spec;
	g_autoptr(LrgAirPulse) pulse = NULL;
	gfloat                *samples;
	gfloat                 at[3] = { (gfloat) foot->at[0], (gfloat) foot->at[1] + 0.02f, (gfloat) foot->at[2] };
	guint                  n;

	memset (&under, 0, sizeof under);
	(void) find_ground (foot->at[0], foot->at[1], foot->at[2], &under, self);
	lrg_footstep_init (&self->last, self->sounds);
	lrg_footwear_get_spec (lrg_stride_get_footwear (self->stride), &spec);
	self->last.weight = 9.80665 * (gdouble) self->mass;
	self->last.speed = now->speed;
	self->last.care = (gdouble) self->care;
	self->last.duty = now->duty < 1.0 ? now->duty : 0.65;
	/* who only shuffles puts a foot down for as long as a slow step takes */
	self->last.seconds = now->stride > 0.0 && now->speed > 0.1 ? now->duty * now->stride / now->speed : 0.8;
	self->last.hardness = spec.hardness;
	self->last.shoe = spec.mass;
	self->last.water = under.water;
	self->last.sunk = under.soft ? lrg_footwear_sink (lrg_stride_get_footwear (self->stride), NULL, &under.soil, self->last.weight) : 0.0;
	self->last.seed = 2u * ++self->n_steps + side;
	leave_mark (self, side, foot, &under, &spec);
	if (!self->on_sounds || world == NULL || lrg_air_sound_component_find (world) == NULL)
		return;
	samples = lrg_footstep_synthesize (&self->last, LRG_AIR_PULSE_RATE, &n);
	pulse = lrg_air_pulse_new (LRG_AIR_PULSE_FOOTSTEP, samples, n, at, lrg_world3d_get_fixed_time (world) - (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE);
	g_free (samples);
	if (pulse != NULL)
		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), pulse);
}

void
_lrg_walker_component_leave_print (LrgWalkerComponent *self,
                                   guint               side,
                                   guint               who)
{
	/* how clear a print is, and the hours in which half of that is gone, with no weather: guesses.
	 * On hard floors there is what the sole brings along. */
	static const struct
	{
		gfloat clear, hours;
	} all[] = {
		{ 0.0f, 2.0f }, { 0.0f, 2.0f }, { 0.0f, 2.0f }, { 0.0f, 2.0f }, { 0.0f, 2.0f }, { 0.35f, 0.5f }, { 0.30f, 1.0f },
		{ 0.55f, 6.0f }, { 0.80f, 2.0f }, { 0.12f, 6.0f }, { 0.95f, 12.0f }, { 1.0f, 48.0f }, { 0.0f, 2.0f }
	};
	LrgWorld3D     *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgStrideFoot   foot;
	LrgSoleState sole;
	LrgFootwearSpec spec;
	LrgTrailPrint   print;
	gdouble         clear, hours;

	if (world == NULL || self->stride == NULL || side > 1u || (guint) self->last.ground >= G_N_ELEMENTS (all))
		return;
	(void) lrg_stride_get_foot (self->stride, side, &foot);
	(void) lrg_stride_get_sole (self->stride, side, &sole);
	lrg_footwear_get_spec (lrg_stride_get_footwear (self->stride), &spec);
	clear = (gdouble) all[self->last.ground].clear;
	hours = (gdouble) all[self->last.ground].hours;
	if (0.7 * sole.mud > clear)
		clear = 0.7 * sole.mud;
	else if (0.5 * sole.water > clear)
	{
		/* it dries */
		clear = 0.5 * sole.water;
		hours = 0.05;
	}
	/* under water nobody sees it */
	if (self->last.water > 0.02 || !(clear > 0.0))
		return;
	memset (&print, 0, sizeof print);
	memcpy (print.at, foot.at, sizeof print.at);
	print.way = foot.turn;
	print.clear = MIN (clear, 1.0);
	print.fades = 3600.0 * hours;
	print.time = lrg_world3d_get_fixed_time (world);
	print.sole = 1u + ((guint32) spec.tread * 73856093u ^ (guint32) (1000.0 * spec.length + 0.5) * 19349663u ^ (guint32) (1000.0 * spec.width + 0.5) * 83492791u) % 0x7ffffffeu;
	if (who == 0)
	{
		const gchar *name = lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (self)));

		who = 0x80000000u | g_str_hash (name != NULL ? name : "");
	}
	print.who = who;
	(void) lrg_trail_add (lrg_trail_of (world), &print);
}

/* A foot has gone too far and too fast.  Somebody with a living body falls with it: it takes
 * them over as they move, and the foot is swept away by what it slid with. */
static void
fall (LrgWalkerComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *living = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT) : NULL;
	LrgStrideFoot feet[2];
	guint         side;
	gdouble       ahead;

	if (living == NULL || !lrg_component_get_enabled (living) || !lrg_living_component_wake (LRG_LIVING_COMPONENT (living)))
		return;
	(void) lrg_stride_get_foot (self->stride, 0, &feet[0]);
	(void) lrg_stride_get_foot (self->stride, 1, &feet[1]);
	side = feet[0].slid > feet[1].slid ? 0u : 1u;
	/* the floor holds them as badly as it held the foot */
	_lrg_living_component_set_grip (LRG_LIVING_COMPONENT (living), feet[side].load > 0.0 ? (gfloat) CLAMP (feet[side].holds / feet[side].load, 0.02, 2.0) : 0.1f, SLICK);
	/* it slides against the push of the ground: some kg of the leg at 1.5 m/s and more */
	ahead = feet[side].push[0] > 0.0 ? -1.0 : 1.0;
	{
		const gfloat much = 9.0f * MIN (1.5f + 4.0f * (gfloat) feet[side].slid, 3.0f);
		const gfloat push[3] = { much * (gfloat) (ahead * cos (feet[side].turn)), 0.25f * much, -much * (gfloat) (ahead * sin (feet[side].turn)) };

		(void) lrg_living_component_push (LRG_LIVING_COMPONENT (living), side == 0 ? "foot.L" : "foot.R", push, NULL);
	}
}

static void
tell (LrgWalkerComponent *self)
{
	LrgStrideReading now;
	LrgStrideFoot    feet[2];
	guint            i;

	lrg_stride_read (self->stride, &now);
	for (i = 0; i < 2u; i++)
		(void) lrg_stride_get_foot (self->stride, i, &feet[i]);
	/* guests make the same of the same state */
	if ((feet[0].down && !self->down[0]) || (feet[1].down && !self->down[1]) || now.slips != self->slips || (now.falls && !self->fallen))
		_lrg_air_net_tell_thing (LRG_COMPONENT (self), lrg_world3d_get_fixed_time (lrg_component_get_world3d (LRG_COMPONENT (self))), NULL);
	for (i = 0; i < 2u; i++)
	{
		if (feet[i].down && !self->down[i])
		{
			take_step (self, i, &feet[i], &now);
			g_signal_emit (self, signals[SIGNAL_STEPPED], 0, i);
		}
		if (self->stride == NULL)
			return;
		self->down[i] = feet[i].down;
	}
	if (now.slips != self->slips)
	{
		self->slips = now.slips;
		g_signal_emit (self, signals[SIGNAL_SLIPPED], 0, feet[0].slid > feet[1].slid ? 0u : 1u);
	}
	if (now.falls && !self->fallen)
	{
		self->fallen = TRUE;
		fall (self);
		g_signal_emit (self, signals[SIGNAL_FELL], 0);
	}
}

/* How steep it is the way that they go, and how heavy the ground; and what that costs. */
static void
get_tired (LrgWalkerComponent *self,
           gdouble             seconds)
{
	LrgStrideReading now;
	LrgFootwearSpec  spec;
	guint            i;
	gdouble          slope = 0.0;
	gdouble          sunk = 0.0;
	guint            n = 0;

	for (i = 0; i < 2u; i++)
	{
		LrgStrideFoot foot;

		(void) lrg_stride_get_foot (self->stride, i, &foot);
		if (!foot.down)
			continue;
		slope -= (foot.normal[0] * lrg_det_cos (foot.turn) - foot.normal[2] * lrg_det_sin (foot.turn)) / foot.normal[1];
		sunk = MAX (sunk, foot.sunk);
		n++;
	}
	if (n > 0)
		self->slope += (slope / n - self->slope) * MIN (seconds / 0.5, 1.0);
	/* bent legs cost more: a guess */
	self->terrain = lrg_effort_get_terrain (self->last.ground, sunk) * (1.0 + 0.6 * (gdouble) self->crouch);
	if (!self->on_effort)
		return;
	if (self->effort == NULL)
		self->effort = lrg_effort_new (MAX ((gdouble) (self->mass - self->load), 1.0), (gdouble) self->fitness);
	lrg_stride_read (self->stride, &now);
	lrg_footwear_get_spec (lrg_stride_get_footwear (self->stride), &spec);
	lrg_effort_step (self->effort, lrg_effort_get_power (MAX ((gdouble) (self->mass - self->load), 1.0), (gdouble) self->load, 2.0 * spec.mass, now.speed, self->slope, self->terrain), seconds);
}

/* Physics has the body of somebody who was knocked over, or slipped: the feet wait until they
 * stand again, and are under them then. */
static gboolean
is_held (LrgWalkerComponent *self,
         LrgEntity3D        *entity,
         const gdouble      *at,
         gdouble             turn)
{
	LrgComponent *living = lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT);

	if (living != NULL && lrg_living_component_get_body (LRG_LIVING_COMPONENT (living)) != NULL)
	{
		self->held = TRUE;
		return TRUE;
	}
	if (self->held)
	{
		self->held = FALSE;
		self->fallen = FALSE;
		lrg_stride_place (self->stride, at[0], at[1], at[2], turn);
	}
	return FALSE;
}

static void
ensure_stride (LrgWalkerComponent *self,
               LrgEntity3D        *entity)
{
	if (self->stride == NULL)
	{
		self->stride = lrg_stride_new (measure_leg (self, entity), (gdouble) self->mass);
		lrg_stride_set_ground (self->stride, find_ground, self, NULL);
		lrg_stride_set_care (self->stride, (gdouble) self->care);
		lrg_stride_set_crouch (self->stride, (gdouble) self->crouch);
		self->stale = TRUE;
	}
	if (self->stale)
	{
		g_autoptr(LrgFootwear) shoe = find_footwear (self->footwear);

		self->stale = FALSE;
		lrg_stride_set_footwear (self->stride, shoe);
	}
}

static void
put_saved (LrgWalkerComponent *self)
{
	g_autoptr(GBytes)         bytes = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("walker3d: what was saved does not fit: %s", error->message);
}

/* what the host of a match said of them */
static void
hear (LrgWalkerComponent *self,
      gfloat              step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		if (told.how == AIR_NET_THING_MARKS)
		{
			LrgSoleMarks *marks = _lrg_sole_marks_new (self->max_marks);

			if (_lrg_sole_marks_unpack (marks, told.state))
			{
				g_clear_pointer (&self->marks, _lrg_sole_marks_free);
				self->marks = g_steal_pointer (&marks);
			}
			g_clear_pointer (&marks, _lrg_sole_marks_free);
		}
		else if (_lrg_air_net_load (self, told.state) && told.how == AIR_NET_THING_DOES && self->stride != NULL)
			tell (self);
		_lrg_air_net_told_clear (&told);
	}
}

GBytes *
_lrg_walker_component_pack_marks (LrgWalkerComponent *self)
{
	return lrg_walker_component_get_n_marks (self) > 0 ? _lrg_sole_marks_pack (self->marks) : NULL;
}

static void
lrg_walker_component_fixed_update (LrgComponent *component,
                                   gfloat        step)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	gdouble             at[3];
	gdouble             turn;

	if (entity == NULL || !(step > 0.0f))
		return;
	if (!self->asked || self->said != lrg_substance_parts_get_generation ())
	{
		self->said = lrg_substance_parts_get_generation ();
		self->asked = TRUE;
		/* somebody gave it feet, so it has them unless somebody says not */
		self->on = lrg_substance_part_get_state (G_OBJECT (entity), LRG_FOOT_SYSTEM_FOOTING) != LRG_SUBSTANCE_SWITCH_OFF;
		self->on_effort = lrg_substance_part_get_state (G_OBJECT (entity), LRG_FOOT_SYSTEM_EFFORT) == LRG_SUBSTANCE_SWITCH_ON;
		if (!self->on_effort)
			g_clear_object (&self->effort);
		self->on_sounds = lrg_substance_part_get_state (G_OBJECT (entity), LRG_FOOT_SYSTEM_FOOTSTEPS) != LRG_SUBSTANCE_SWITCH_OFF;
	}
	look_around (self, entity);
	if (!self->on)
		return;
	read_entity (entity, at, &turn);
	ensure_stride (self, entity);
	if (self->saved != NULL)
		put_saved (self);
	hear (self, step);
	/* who heard of a step may have taken them away */
	if (lrg_component_get_entity (component) != entity || lrg_component_get_world3d (component) == NULL || self->stride == NULL)
		return;
	if (is_held (self, entity, at, turn))
		return;
	self->gives = NULL;
	lrg_stride_step (self->stride, at[0], at[1], at[2], turn, (gdouble) step);
	leave_prints (self);
	get_tired (self, (gdouble) step);
	if (self->marks != NULL)
		_lrg_sole_marks_step (self->marks, (gdouble) step);
	/* the host says when a foot comes down; between that the feet go by themselves */
	if (!_lrg_air_net_is_told (component))
		tell (self);
}

LrgStride *
lrg_walker_component_get_stride (LrgWalkerComponent *self)
{
	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), NULL);
	return self->stride;
}

gdouble
lrg_walker_component_get_speed (LrgWalkerComponent *self,
                                gdouble             wanted)
{
	LrgStrideReading now;

	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), 0.0);
	if (!(wanted > 0.0))
		return 0.0;
	if (self->stride == NULL || !self->on)
		return wanted;
	if (self->fallen)
		return 0.0;
	if (self->effort != NULL)
	{
		LrgFootwearSpec spec;

		lrg_footwear_get_spec (lrg_stride_get_footwear (self->stride), &spec);
		wanted = lrg_effort_get_speed (self->effort, wanted, (gdouble) self->load, 2.0 * spec.mass, self->slope, self->terrain);
	}
	lrg_stride_read (self->stride, &now);
	return wanted * now.gives;
}

guint
lrg_walker_component_get_n_marks (LrgWalkerComponent *self)
{
	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), 0);
	return self->marks != NULL ? _lrg_sole_marks_get_n (self->marks) : 0;
}

gboolean
lrg_walker_component_get_mark (LrgWalkerComponent *self,
                               guint               index,
                               LrgSoleMark        *out)
{
	const LrgSoleMark *mark;

	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	mark = self->marks != NULL ? _lrg_sole_marks_get (self->marks, index) : NULL;
	memset (out, 0, sizeof *out);
	if (mark == NULL)
		return FALSE;
	*out = *mark;
	return TRUE;
}

/* the decals of a level are collected after all updates */
static void
lrg_walker_component_late_update (LrgComponent *component,
                                  gfloat        delta)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);

	(void) delta;
	if (self->marks != NULL && self->stride != NULL && world != NULL)
		_lrg_sole_marks_show (self->marks, world, lrg_stride_get_footwear (self->stride));
}

LrgEffort *
lrg_walker_component_get_effort (LrgWalkerComponent *self)
{
	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), NULL);
	return self->effort;
}

gboolean
lrg_walker_component_get_step (LrgWalkerComponent *self,
                               LrgFootstep        *out)
{
	g_return_val_if_fail (LRG_IS_WALKER_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	*out = self->last;
	return self->n_steps > 0;
}

void
lrg_walker_component_get_up (LrgWalkerComponent *self)
{
	LrgEntity3D *entity;
	gdouble      at[3];
	gdouble      turn;

	g_return_if_fail (LRG_IS_WALKER_COMPONENT (self));

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	self->fallen = FALSE;
	if (entity == NULL || self->stride == NULL)
		return;
	read_entity (entity, at, &turn);
	lrg_stride_place (self->stride, at[0], at[1], at[2], turn);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define STATE_VERSION (1u)

static const gchar *
lrg_walker_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "walker3d";
}

static void
lrg_walker_component_save_state (LrgSimStateful *stateful,
                                 LrgStateBuffer *buffer)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (stateful);
	guint               i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (self->stride != NULL ? 1u : 0u) | (self->effort != NULL ? 2u : 0u) | (self->fallen ? 4u : 0u) | (self->down[0] ? 8u : 0u) | (self->down[1] ? 16u : 0u));
	lrg_state_buffer_write_uint32 (buffer, self->slips);
	lrg_state_buffer_write_uint32 (buffer, self->n_steps);
	/* what is worked out from the last step: how heavy the ground is */
	lrg_state_buffer_write_uint32 (buffer, (guint32) self->last.ground);
	lrg_state_buffer_write_double (buffer, self->slope);
	lrg_state_buffer_write_double (buffer, self->terrain);
	for (i = 0; i < 2u; i++)
	{
		lrg_state_buffer_write_uint32 (buffer, self->pressed[i]);
		lrg_state_buffer_write_double (buffer, self->smeared[i]);
	}
	for (i = 0; i < 3u; i++)
		lrg_state_buffer_write_double (buffer, self->dirt[i]);
	if (self->stride != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->stride), buffer);
	if (self->effort != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->effort), buffer);
}

/* Reads it; what it changed before something was wrong is changed. */
static gboolean
read_state (LrgWalkerComponent  *self,
            LrgStateBuffer      *buffer,
            GError             **error)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint8  flags = lrg_state_buffer_read_uint8 (buffer);
	const guint32 slips = lrg_state_buffer_read_uint32 (buffer);
	const guint32 n_steps = lrg_state_buffer_read_uint32 (buffer);
	const guint32 ground = lrg_state_buffer_read_uint32 (buffer);
	gdouble       numbers[7];
	guint32       pressed[2];
	gboolean      good = TRUE;
	guint         i;

	numbers[0] = lrg_state_buffer_read_double (buffer);
	numbers[1] = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < 2u; i++)
	{
		pressed[i] = lrg_state_buffer_read_uint32 (buffer);
		numbers[2u + i] = lrg_state_buffer_read_double (buffer);
	}
	for (i = 0; i < 3u; i++)
		numbers[4u + i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		good = good && fabs (numbers[i]) <= 1e9;
	if (!good || version != STATE_VERSION || (flags & 0xe0u) != 0 || ground > (guint32) LRG_FOOTSTEP_GROUND_ICE || ((flags & 1u) != 0 && entity == NULL))
	{
		g_set_error (error, LRG_FOOTWEAR_ERROR, LRG_FOOTWEAR_ERROR_FILE, "this is no state of a walker");
		return FALSE;
	}
	if ((flags & 1u) != 0)
	{
		ensure_stride (self, entity);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->stride), buffer, error))
			return FALSE;
	}
	else
		g_clear_object (&self->stride);
	if ((flags & 2u) != 0)
	{
		if (self->effort == NULL)
			self->effort = lrg_effort_new ((gdouble) self->mass, (gdouble) self->fitness);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->effort), buffer, error))
			return FALSE;
	}
	else
		g_clear_object (&self->effort);
	self->fallen = (flags & 4u) != 0;
	self->down[0] = (flags & 8u) != 0;
	self->down[1] = (flags & 16u) != 0;
	self->slips = slips;
	self->n_steps = n_steps;
	self->last.ground = (LrgFootstepGround) ground;
	self->slope = numbers[0];
	self->terrain = numbers[1];
	for (i = 0; i < 2u; i++)
	{
		self->pressed[i] = pressed[i];
		self->smeared[i] = numbers[2u + i];
	}
	for (i = 0; i < 3u; i++)
		self->dirt[i] = numbers[4u + i];
	return TRUE;
}

static gboolean
lrg_walker_component_load_state (LrgSimStateful  *stateful,
                                 LrgStateBuffer  *buffer,
                                 GError         **error)
{
	LrgWalkerComponent       *self = LRG_WALKER_COMPONENT (stateful);
	g_autoptr(LrgStateBuffer) before = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) back = NULL;
	g_autoptr(GBytes)         bytes = NULL;

	lrg_walker_component_save_state (stateful, before);
	if (read_state (self, buffer, error))
		return TRUE;
	/* as if nothing had been */
	bytes = lrg_state_buffer_to_bytes (before);
	back = lrg_state_buffer_new_from_bytes (bytes);
	(void) read_state (self, back, NULL);
	return FALSE;
}

static void
lrg_walker_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_walker_component_get_state_id;
	iface->save_state = lrg_walker_component_save_state;
	iface->load_state = lrg_walker_component_load_state;
}

static const gchar *
lrg_walker_component_get_save_id (LrgSaveable *saveable)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (saveable);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "walker";
	g_free (self->save_id);
	self->save_id = g_strconcat ("walker-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_walker_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (saveable);
	g_autoptr(GBytes)   bytes = NULL;
	g_autofree gchar   *text = NULL;
	gconstpointer       data;
	gsize               size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_walker_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "walker", text);
	/* marks are only seen: a match does without */
	if (lrg_walker_component_get_n_marks (self) > 0)
	{
		g_autoptr(GBytes) marks = _lrg_sole_marks_pack (self->marks);
		g_autofree gchar *all = NULL;

		data = g_bytes_get_data (marks, &size);
		all = g_base64_encode (data, size);
		lrg_save_context_write_string (context, "marks", all);
	}
	return TRUE;
}

static gboolean
lrg_walker_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (saveable);
	const gchar        *text = lrg_save_context_read_string (context, "walker", NULL);
	guchar             *data;
	gsize               size;

	(void) error;
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	g_clear_pointer (&self->marks, _lrg_sole_marks_free);
	text = lrg_save_context_read_string (context, "marks", NULL);
	if (text != NULL)
	{
		g_autoptr(GBytes) marks = NULL;

		data = g_base64_decode (text, &size);
		marks = g_bytes_new_take (data, size);
		self->marks = _lrg_sole_marks_new (self->max_marks);
		if (!_lrg_sole_marks_unpack (self->marks, marks))
			g_warning ("walker3d: the marks that were saved are damaged");
	}
	return TRUE;
}

static void
lrg_walker_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_walker_component_get_save_id;
	iface->save = lrg_walker_component_save;
	iface->load = lrg_walker_component_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_walker_component_detached_entity (LrgComponent *component,
                                      LrgEntity3D  *entity)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (component);

	(void) entity;
	let_go (self);
	g_clear_object (&self->stride);
	g_clear_object (&self->effort);
	g_clear_pointer (&self->marks, _lrg_sole_marks_free);
	self->asked = FALSE;
}

static void
lrg_walker_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FOOTWEAR:
		g_value_set_string (value, self->footwear);
		break;
	case PROP_MASS:
		g_value_set_float (value, self->mass);
		break;
	case PROP_LEG:
		g_value_set_float (value, self->leg);
		break;
	case PROP_CARE:
		g_value_set_float (value, self->care);
		break;
	case PROP_CROUCH:
		g_value_set_float (value, self->crouch);
		break;
	case PROP_LOAD:
		g_value_set_float (value, self->load);
		break;
	case PROP_FITNESS:
		g_value_set_float (value, self->fitness);
		break;
	case PROP_MAX_MARKS:
		g_value_set_uint (value, self->max_marks);
		break;
	case PROP_GROUND_MASK:
		g_value_set_uint (value, self->mask);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_walker_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FOOTWEAR:
		g_free (self->footwear);
		self->footwear = g_value_dup_string (value);
		self->stale = TRUE;
		break;
	case PROP_MASS:
		self->mass = g_value_get_float (value);
		if (self->stride != NULL)
			lrg_stride_set_mass (self->stride, (gdouble) self->mass);
		break;
	case PROP_LEG:
		self->leg = g_value_get_float (value);
		break;
	case PROP_CARE:
		self->care = g_value_get_float (value);
		if (self->stride != NULL)
			lrg_stride_set_care (self->stride, (gdouble) self->care);
		break;
	case PROP_CROUCH:
		self->crouch = g_value_get_float (value);
		if (self->stride != NULL)
			lrg_stride_set_crouch (self->stride, (gdouble) self->crouch);
		break;
	case PROP_LOAD:
		self->load = g_value_get_float (value);
		break;
	case PROP_FITNESS:
		self->fitness = g_value_get_float (value);
		break;
	case PROP_MAX_MARKS:
		self->max_marks = g_value_get_uint (value);
		if (self->marks != NULL)
			_lrg_sole_marks_set_most (self->marks, self->max_marks);
		break;
	case PROP_GROUND_MASK:
		self->mask = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_walker_component_dispose (GObject *object)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (object);

	let_go (self);
	g_clear_object (&self->stride);
	g_clear_object (&self->effort);
	g_clear_pointer (&self->marks, _lrg_sole_marks_free);
	G_OBJECT_CLASS (lrg_walker_component_parent_class)->dispose (object);
}

static void
lrg_walker_component_finalize (GObject *object)
{
	LrgWalkerComponent *self = LRG_WALKER_COMPONENT (object);

	g_free (self->footwear);
	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_bytes_unref);
	g_hash_table_unref (self->grips);
	G_OBJECT_CLASS (lrg_walker_component_parent_class)->finalize (object);
}

static void
lrg_walker_component_class_init (LrgWalkerComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = (GParamFlags) (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	object_class->get_property = lrg_walker_component_get_property;
	object_class->set_property = lrg_walker_component_set_property;
	object_class->dispose = lrg_walker_component_dispose;
	object_class->finalize = lrg_walker_component_finalize;
	component_class->fixed_update = lrg_walker_component_fixed_update;
	component_class->late_update = lrg_walker_component_late_update;
	component_class->detached_entity = lrg_walker_component_detached_entity;

	/**
	 * LrgWalkerComponent:footwear:
	 *
	 * What is on the feet: a kind such as "boot", the name of a file in the folder
	 * `footwear`, or a path; empty for bare feet.
	 *
	 * Since: 0.51
	 */
	props[PROP_FOOTWEAR] = g_param_spec_string ("footwear", NULL, "A kind such as boot or tennis, a name, or a file; empty: bare feet", NULL, rw);
	/**
	 * LrgWalkerComponent:mass:
	 *
	 * kg with all that is carried.
	 *
	 * Since: 0.51
	 */
	props[PROP_MASS] = g_param_spec_float ("mass", NULL, "kg with all that is carried", 1.0f, 1000.0f, 75.0f, rw);
	/**
	 * LrgWalkerComponent:leg:
	 *
	 * m from the ground to the hip; 0 measures the bones of the person beside it.  Counts
	 * for feet that are made after it was set.
	 *
	 * Since: 0.51
	 */
	props[PROP_LEG] = g_param_spec_float ("leg", NULL, "m from the ground to the hip; 0: as the bones have it", 0.0f, 3.0f, 0.0f, rw);
	/**
	 * LrgWalkerComponent:care:
	 *
	 * 0 for a usual walk, 1 for one that puts each foot down as softly as can be.
	 *
	 * Since: 0.51
	 */
	props[PROP_CARE] = g_param_spec_float ("care", NULL, "How softly feet are put down", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgWalkerComponent:crouch:
	 *
	 * 0 upright, 1 as low as one can go on two feet.
	 *
	 * Since: 0.51
	 */
	props[PROP_CROUCH] = g_param_spec_float ("crouch", NULL, "How low they go", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgWalkerComponent:load:
	 *
	 * How many kg of #LrgWalkerComponent:mass are carried and not the body: climbing with
	 * them tires.
	 *
	 * Since: 0.51
	 */
	props[PROP_LOAD] = g_param_spec_float ("load", NULL, "kg of the mass that are carried", 0.0f, 500.0f, 0.0f, rw);
	/**
	 * LrgWalkerComponent:fitness:
	 *
	 * ml of oxygen a minute for each kg at the most: 30 for somebody who sits all day, 45 for
	 * one who moves, 70 for an athlete.  Counts from when somebody begins to get tired.
	 *
	 * Since: 0.51
	 */
	props[PROP_FITNESS] = g_param_spec_float ("fitness", NULL, "ml of oxygen a minute for each kg: 30 unfit, 45 usual, 70 an athlete", 15.0f, 95.0f, 45.0f, rw);
	/**
	 * LrgWalkerComponent:max-marks:
	 *
	 * The most marks that dirty and wet soles have on hard floors at a time: a new one takes
	 * the place of the oldest.  0: they leave none.
	 *
	 * Since: 0.51
	 */
	props[PROP_MAX_MARKS] = g_param_spec_uint ("max-marks", NULL, "The most marks on hard floors at a time; 0: none", 0, 1000, 60, rw);
	/**
	 * LrgWalkerComponent:ground-mask:
	 *
	 * Layers of the physics that feet stand on.
	 *
	 * Since: 0.51
	 */
	props[PROP_GROUND_MASK] = g_param_spec_uint ("ground-mask", NULL, "Layers of the physics that feet stand on", 0, G_MAXUINT, G_MAXUINT, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgWalkerComponent::stepped:
	 * @self: the walker
	 * @side: 0 left, 1 right
	 *
	 * A foot was put down.
	 *
	 * Since: 0.51
	 */
	signals[SIGNAL_STEPPED] = g_signal_new ("stepped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgWalkerComponent::slipped:
	 * @self: the walker
	 * @side: 0 left, 1 right
	 *
	 * A foot slipped so far that one feels it.
	 *
	 * Since: 0.51
	 */
	signals[SIGNAL_SLIPPED] = g_signal_new ("slipped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgWalkerComponent::fell:
	 * @self: the walker
	 *
	 * A foot slipped too far and too fast to be caught.  What a fall is the game decides;
	 * lrg_walker_component_get_up() ends it.
	 *
	 * Since: 0.51
	 */
	signals[SIGNAL_FELL] = g_signal_new ("fell", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_walker_component_init (LrgWalkerComponent *self)
{
	self->mass = 75.0f;
	self->fitness = 45.0f;
	self->max_marks = 60;
	self->terrain = 1.0;
	self->mask = G_MAXUINT;
	self->grips = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	self->down[0] = self->down[1] = TRUE;
}

LrgWalkerComponent *
lrg_walker_component_new (void)
{
	return g_object_new (LRG_TYPE_WALKER_COMPONENT, NULL);
}
