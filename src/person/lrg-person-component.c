/* lrg-person-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every update: the graph gives a pose; the root goes to the entity or to
 * a seat; head, eyes, lids and mouth get their own small movements; hands
 * go to the wheel; chains (hems, scarves) swing in the world; the result
 * is a palette for the skinned model component this one adds beside
 * itself, which draws it, casts its shadows and gives it velocity.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-person-component.h"
#include "lrg-person-component-private.h"
#include "lrg-person-limp-private.h"
#include "../core/lrg-data-folders-private.h"
#include "lrg-person-private.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../automotive/lrg-car-occupants-private.h"
#include "../automotive/lrg-occupant-private.h"
#include "../animation/lrg-animation-layer.h"
#include "../animation/lrg-animation-state-machine.h"
#include "../animation/lrg-rig-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"
#include "../world3d/lrg-world3d-renderer-private.h"
#include "../graphics/lrg-model-animator.h"
#include "../groom/lrg-groom-private.h"
#include "lrg-headwear-private.h"
#include "lrg-person-private.h"
#include "lrg-person-hair-private.h"
#include "lrg-person-near-private.h"

/* what a unit a second of wind adds to the speed of a chain every second */
#define WIND_PUSH (0.5f)

/* The bones the face and the gaze are made of.  A rig may lack any. */
enum
{
	BONE_NECK, BONE_HEAD, BONE_JAW,
	BONE_EYE_L, BONE_EYE_R, BONE_LID_UP_L, BONE_LID_UP_R, BONE_LID_LOW_L, BONE_LID_LOW_R,
	BONE_BROW_IN_L, BONE_BROW_IN_R, BONE_BROW_OUT_L, BONE_BROW_OUT_R,
	BONE_CORNER_L, BONE_CORNER_R, BONE_LIP_UP, BONE_LIP_LOW, BONE_CHEEK_L, BONE_CHEEK_R,
	BONE_HIPS,
	N_FACE_BONES
};

static const gchar *const bone_names[N_FACE_BONES] = {
	"neck", "head", "jaw",
	"eye.L", "eye.R", "lid_up.L", "lid_up.R", "lid_low.L", "lid_low.R",
	"brow_in.L", "brow_in.R", "brow_out.L", "brow_out.R",
	"corner.L", "corner.R", "lip_up", "lip_low", "cheek.L", "cheek.R",
	"hips"
};

/* How far the parts of the mouth are from closed: metres and degrees. */
typedef struct
{
	gfloat open;     /* jaw, 0 .. 1 */
	gfloat round;    /* lips forwards and together */
	gfloat wide;     /* corners apart */
	gfloat press;    /* lips pressed on each other */
} Mouth;

/* A face, as moves of its parts. */
typedef struct
{
	gfloat brow_in, brow_out;      /* up, millimetres */
	gfloat brow_close;             /* towards each other */
	gfloat lid;                    /* upper lid down, share of closed */
	gfloat lid_low;                /* lower lid up, share */
	gfloat corner_up, corner_out;  /* millimetres */
	gfloat cheek;                  /* up, millimetres */
	gfloat open;                   /* jaw */
} Face;

static const Face faces[] = {
	{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
	{ 0.6f, 1.0f, 0.0f, 0.10f, 0.45f, 4.2f, 3.6f, 2.8f, 0.03f },
	{ 4.0f, -1.0f, 1.5f, 0.05f, 0.15f, -2.2f, -0.6f, 0.5f, 0.0f },
	{ 4.5f, 5.0f, 0.0f, -0.30f, -0.1f, -0.5f, -1.5f, 0.0f, 0.35f },
	{ -3.5f, -1.0f, 3.0f, 0.18f, 0.35f, -1.6f, -0.5f, 1.0f, 0.0f }
};

/* A joint of a chain: where its far end is, seen from the root of the body
 * but along the axes of the world, and how it moves against the root. */
typedef struct
{
	gfloat at[3];
	gfloat way[3];     /* metres a second */
} Swing;

/* A bone that was pushed, and comes back. */
typedef struct
{
	guint  bone;
	gfloat turn[3];    /* degrees */
	gfloat spin[3];    /* degrees a second */
} Push;

/* A limb whose end is wanted at a place. */
typedef struct
{
	guint  limb;
	gfloat at[3];      /* in the world */
	gfloat weight;     /* eased */
	gfloat seconds;    /* to get there */
	gboolean wanted;
	gfloat toward[3];  /* in the world: where the palm looks; 0: as the animation has the hand */
} Reach;

struct _LrgPersonComponent
{
	LrgComponent              parent_instance;

	gchar                    *file;
	LrgPerson                *person;
	LrgPerson                *coming;        /* being made in the background */
	gboolean                  tried;         /* loading happened, whatever came of it */
	gboolean                  wait;          /* the first update waits for the body */
	LrgRig                   *rig;           /* of the person */
	LrgSkeleton              *skeleton;
	LrgAnimGraph             *graph;
	gboolean                  has_speed, has_turn, has_seated, has_speaking;

	LrgSkinnedModelComponent *model;         /* beside us, owned by the entity */
	LrgModelAnimator         *levels[LRG_PERSON_LEVELS];
	GArray                   *parts[LRG_PERSON_LEVELS];
	gboolean                  level_failed[LRG_PERSON_LEVELS];
	gint                      level;         /* drawn now, -1 none */
	gfloat                    middle_distance, far_distance;

	LrgBonePose              *local, *world;
	gfloat                   *palette;
	guint                     n_bones;
	gint                      bone[N_FACE_BONES];

	/* where it is */
	gfloat                    last[3];       /* of the entity */
	gfloat                    last_heading;
	gboolean                  has_last;
	gfloat                    speed, turning;
	LrgBonePose               root;          /* in the world */

	/* in the water */
	LrgPersonSwim             swim;
	gfloat                    swim_phase;
	gfloat                    swim_share;
	LrgPersonSwim             swam;          /* the style of the frame before */
	gfloat                    swim_last[4][3];
	gfloat                    swim_rest[4][3];  /* of the style before, that fades */

	/* the seat */
	gchar                    *seat;
	gchar                    *wheel;
	gfloat                    wheel_radius;
	gfloat                    seat_time;
	gfloat                    seated;        /* 0 stands .. 1 sits */
	LrgBonePose               from;          /* the root when it began to sit down */
	LrgBonePose               out_of;        /* the last seat, against the entity */
	gboolean                  sits;

	gchar                    *drives;        /* a motor-vehicle3d */
	gfloat                    braking;       /* 0: the right foot is on the throttle, 1: on the brake */
	gfloat                    clutching;     /* 0: the left foot rests, 1: on the clutch */
	gfloat                    levering;      /* 0: the right hand is on the wheel, 1: on the lever */
	gfloat                    torn[2];       /* 0: the hand is where it belongs, 1: a crash has it */
	LrgMotorVehicleComponent *belted_in;     /* weak: a car that knows who is in its seat */
	LrgOccupantSeat           belted_on;
	LrgOccupantReading        thrown;        /* where it had them last */
	gfloat                    throws;        /* 1: it has them .. 0: they sit as they like */

	gfloat                    steering;      /* degrees, to the right */
	gfloat                    wheel_turn[4]; /* of the wheel's entity when it is straight */
	LrgEntity3D              *wheel_known;   /* whose; only compared */

	/* the gaze */
	gchar                    *look_at;
	gfloat                    look_height;
	gfloat                    look_weight;
	gfloat                    gaze[2];       /* yaw, pitch of head and eyes together, degrees */
	gfloat                    head_way[2];   /* what the head has done of it */
	gfloat                    attention;     /* 0 .. 1 eased */
	gfloat                    dart[2], dart_left;

	/* the face */
	LrgPersonExpression       expression;
	gfloat                    expression_weight;
	Face                      face;          /* eased */
	gfloat                    blink_left, blink;
	gfloat                    lid_closed, jaw_open, jaw_rest;
	GArray                   *words;         /* Mouth, evenly over the time */
	gfloat                    speech_time, speech_length;
	Mouth                     mouth;         /* eased */

	/* wounds */
	GPtrArray                *own_materials; /* by part, nullable: instead of the shared ones */
	GArray                   *pushes;        /* Push, nullable */

	LrgPersonPoser            poser;         /* nullable */
	gpointer                  poser_data;

	/* strength that goes */
	gfloat                    strength;
	gfloat                    body_mass;
	gfloat                    belly;        /* where what they weigh more or less sits */
	gfloat                    hips;
	gfloat                    shoulders;
	gfloat                    muscle;
	PersonLimp               *limp;          /* nullable */
	gboolean                  limp_failed;
	LrgPersonFeetFunc         feet;          /* nullable: a walker has the legs */
	gpointer                  feet_data;
	LrgPersonFeetFunc         arms;          /* a shooter3d */
	gpointer                  arms_data;
	LrgPersonTakeFunc         taken;         /* nullable: a living body has it */
	gpointer                  taken_data;
	LrgComponent             *upright;       /* the body it walked about in, switched off */
	GArray                   *reaches;       /* Reach, nullable */

	PersonHair               *hair;          /* strands that swing, nullable */
	guint64                   taken_off;     /* by part: it was worn, and is not there any more */
	gboolean                  bareheaded;    /* nothing presses the hair any more */
	gfloat                    flat_time;     /* s that hair stays pressed then */
	gchar                    *wears;         /* instead of what the file says: a name, "none", NULL */
	gfloat                    wears_spare, wears_tilt[3], wears_place[3];
	const LrgPersonSkinClass *skin;          /* flesh, nullable */
	gpointer                  skin_data;

	/* chains */
	gboolean                  swing;
	gfloat                    wind[3];
	GArray                   *swings;        /* Swing per joint of all chains */
	gboolean                  swings_fresh;
	gfloat                    way[3];        /* of the root, metres a second */
	gfloat                    swung_way[3];  /* the same when the chains last moved */
	gfloat                    time;
	GRand                    *random;
};

G_DEFINE_FINAL_TYPE (LrgPersonComponent, lrg_person_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_PERSON_PATH,
	PROP_SEAT,
	PROP_WHEEL,
	PROP_WHEEL_RADIUS,
	PROP_STEERING,
	PROP_SEAT_TIME,
	PROP_LOOK_AT,
	PROP_LOOK_HEIGHT,
	PROP_LOOK_WEIGHT,
	PROP_EXPRESSION,
	PROP_EXPRESSION_WEIGHT,
	PROP_SWING,
	PROP_WIND,
	PROP_MIDDLE_DISTANCE,
	PROP_FAR_DISTANCE,
	PROP_LID_ANGLE,
	PROP_JAW_ANGLE,
	PROP_JAW_REST,
	PROP_WAIT,
	PROP_STRENGTH,
	PROP_BODY_MASS,
	PROP_BELLY,
	PROP_HIPS,
	PROP_SHOULDERS,
	PROP_MUSCLE,
	PROP_DRIVES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_person_expression_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_PERSON_EXPRESSION_NEUTRAL, "LRG_PERSON_EXPRESSION_NEUTRAL", "neutral" },
			{ LRG_PERSON_EXPRESSION_SMILE, "LRG_PERSON_EXPRESSION_SMILE", "smile" },
			{ LRG_PERSON_EXPRESSION_CONCERN, "LRG_PERSON_EXPRESSION_CONCERN", "concern" },
			{ LRG_PERSON_EXPRESSION_SURPRISE, "LRG_PERSON_EXPRESSION_SURPRISE", "surprise" },
			{ LRG_PERSON_EXPRESSION_FROWN, "LRG_PERSON_EXPRESSION_FROWN", "frown" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgPersonExpression"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Small arithmetic
 * ========================================================================== */

static gfloat
ease (gfloat x)
{
	x = CLAMP (x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

/* The part of the way to go in this step for something that takes about
 * @seconds to arrive. */
static gfloat
follow (gfloat delta,
        gfloat seconds)
{
	return 1.0f - expf (-delta * 3.0f / MAX (seconds, 1e-3f));
}

/* Place and turn of a matrix without its scale. */
static void
pose_from_matrix (const gfloat *m,
                  LrgBonePose  *pose)
{
	gfloat r[3][3], *q = &pose->rotation_x, t;
	guint  i, k;

	lrg_bone_pose_set_identity (pose);
	for (i = 0; i < 3; i++)
	{
		const gfloat len = sqrtf (m[i * 4] * m[i * 4] + m[i * 4 + 1] * m[i * 4 + 1] + m[i * 4 + 2] * m[i * 4 + 2]);

		for (k = 0; k < 3; k++)
			r[k][i] = len > 1e-9f ? m[i * 4 + k] / len : (i == k ? 1.0f : 0.0f);
	}
	pose->position_x = m[12];
	pose->position_y = m[13];
	pose->position_z = m[14];
	t = r[0][0] + r[1][1] + r[2][2];
	if (t > 0.0f)
	{
		const gfloat s = 2.0f * sqrtf (t + 1.0f);

		q[3] = 0.25f * s;
		q[0] = (r[2][1] - r[1][2]) / s;
		q[1] = (r[0][2] - r[2][0]) / s;
		q[2] = (r[1][0] - r[0][1]) / s;
	}
	else
	{
		const guint  a = r[0][0] > r[1][1] ? (r[0][0] > r[2][2] ? 0 : 2) : (r[1][1] > r[2][2] ? 1 : 2);
		const guint  b = (a + 1) % 3, c = (a + 2) % 3;
		const gfloat s = 2.0f * sqrtf (MAX (1.0f + r[a][a] - r[b][b] - r[c][c], 1e-9f));

		q[a] = 0.25f * s;
		q[b] = (r[b][a] + r[a][b]) / s;
		q[c] = (r[c][a] + r[a][c]) / s;
		q[3] = (r[c][b] - r[b][c]) / s;
	}
}

/* @out = @a then @b in the space of @a. */
static void
pose_compose (const LrgBonePose *a,
              const LrgBonePose *b,
              LrgBonePose       *out)
{
	LrgBonePose r = *b;

	quat_rotate (&a->rotation_x, &b->position_x, &r.position_x);
	r.position_x += a->position_x;
	r.position_y += a->position_y;
	r.position_z += a->position_z;
	quat_mul (&a->rotation_x, &b->rotation_x, &r.rotation_x);
	*out = r;
}

static void
pose_inverse (const LrgBonePose *a,
              LrgBonePose       *out)
{
	const gfloat back[3] = { -a->position_x, -a->position_y, -a->position_z };
	LrgBonePose  r = *a;

	quat_conjugate (&a->rotation_x, &r.rotation_x);
	quat_rotate (&r.rotation_x, back, &r.position_x);
	*out = r;
}

static void
pose_mix (const LrgBonePose *a,
          const LrgBonePose *b,
          gfloat             t,
          LrgBonePose       *out)
{
	LrgBonePose r = *a;

	r.position_x += (b->position_x - a->position_x) * t;
	r.position_y += (b->position_y - a->position_y) * t;
	r.position_z += (b->position_z - a->position_z) * t;
	quat_mix (&a->rotation_x, &b->rotation_x, t, &r.rotation_x);
	*out = r;
}

/* ==========================================================================
 * Making the body
 * ========================================================================== */

static void
drop_body (LrgPersonComponent *self)
{
	guint i;

	/* its bones are those of the rig that goes */
	g_clear_pointer (&self->limp, _lrg_person_limp_free);
	self->limp_failed = FALSE;
	g_clear_pointer (&self->hair, _lrg_person_hair_free);
	g_clear_pointer (&self->reaches, g_array_unref);
	/* the model beside us would draw it for ever */
	if (self->model != NULL)
	{
		lrg_skinned_model_component_set_animator (self->model, NULL);
		lrg_skinned_model_component_set_skeleton (self->model, NULL);
		for (i = 0; i < lrg_skinned_model_component_get_n_submesh_materials (self->model); i++)
			lrg_skinned_model_component_set_submesh_material (self->model, i, NULL);
		_lrg_skinned_model_component_set_stand_in (self->model, NULL, NULL);
	}
	for (i = 0; i < LRG_PERSON_LEVELS; i++)
	{
		g_clear_object (&self->levels[i]);
		g_clear_pointer (&self->parts[i], g_array_unref);
		self->level_failed[i] = FALSE;
	}
	self->level = -1;
	g_clear_object (&self->graph);
	g_clear_object (&self->skeleton);
	g_clear_object (&self->person);
	g_clear_object (&self->coming);
	self->rig = NULL;
	g_clear_pointer (&self->local, g_free);
	g_clear_pointer (&self->world, g_free);
	g_clear_pointer (&self->palette, g_free);
	self->n_bones = 0;
	self->tried = FALSE;
	self->has_last = FALSE;
	self->taken_off = 0;
	self->bareheaded = FALSE;
	self->swings_fresh = FALSE;
	g_clear_pointer (&self->own_materials, g_ptr_array_unref);
	g_clear_pointer (&self->pushes, g_array_unref);
}

static gboolean
graph_has (LrgAnimGraph         *graph,
           const gchar          *name,
           LrgAnimParameterType  type)
{
	guint i;

	for (i = 0; i < lrg_anim_graph_get_parameter_count (graph); i++)
		if (g_strcmp0 (lrg_anim_graph_get_parameter_name (graph, i), name) == 0)
			return lrg_anim_graph_get_parameter_type (graph, name) == type;
	return FALSE;
}

static void
weak_ref_free (gpointer data)
{
	g_weak_ref_clear ((GWeakRef *) data);
	g_free (data);
}

/* People who are there twice are read and made once.  Each thread has its
 * own: an editor's jobs have worlds of their own, and their people's
 * materials stay without pictures. */
static LrgPerson *
get_shared (const gchar  *file,
            GError      **error)
{
	static GPrivate  people = G_PRIVATE_INIT ((GDestroyNotify) g_hash_table_unref);
	GHashTable      *known = (GHashTable *) g_private_get (&people);    /* path -> GWeakRef */
	GWeakRef        *ref;
	LrgPerson       *person;

	if (known == NULL)
	{
		known = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, weak_ref_free);
		g_private_set (&people, known);
	}
	ref = (GWeakRef *) g_hash_table_lookup (known, file);
	person = ref != NULL ? (LrgPerson *) g_weak_ref_get (ref) : NULL;
	if (person != NULL)
		return person;
	person = lrg_person_new_from_file (file, error);
	if (person == NULL)
		return NULL;
	if (ref == NULL)
	{
		ref = g_new0 (GWeakRef, 1);
		g_weak_ref_init (ref, person);
		g_hash_table_insert (known, g_strdup (file), ref);
	}
	else
		g_weak_ref_set (ref, person);
	return person;
}

/* One of their own, for nobody else wears that.  What cannot be put on stays off: they are there
 * without it.  A file is looked for beside their own, then where the game runs; a level has made
 * the names it knows whole before. */
static LrgPerson *
get_dressed (LrgPersonComponent  *self,
             const gchar         *file,
             GError             **error)
{
	g_autoptr(LrgPerson)   person = lrg_person_new_from_file (file, error);
	g_autoptr(LrgHeadwear) headwear = NULL;
	g_autoptr(GError)      why = NULL;

	if (person == NULL)
		return NULL;
	if (strcmp (self->wears, "none") != 0)
	{
		g_autofree gchar *folder = g_path_get_dirname (file);
		g_autofree gchar *own = g_strndup (self->wears, strcspn (self->wears, "#"));
		g_autofree gchar *beside = g_build_filename (folder, own, NULL);

		headwear = lrg_headwear_new_for_name (self->wears, !g_path_is_absolute (own) && g_file_test (beside, G_FILE_TEST_IS_REGULAR) ? folder : NULL, &why);
	}
	if (why == NULL && _lrg_person_wear (person, headwear, self->wears_spare, self->wears_tilt, self->wears_place, &why))
		return (LrgPerson *) g_steal_pointer (&person);
	g_warning ("person: \"%s\" stays off: %s", self->wears, why != NULL ? why->message : "?");
	g_clear_object (&person);
	person = lrg_person_new_from_file (file, error);
	return (LrgPerson *) g_steal_pointer (&person);
}

/* Reads the person and has the body made in the background, so that
 * several people in a level are made side by side. */
static void
begin_body (LrgPersonComponent *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;

	if (self->tried || self->person != NULL || self->coming != NULL || self->file == NULL)
		return;
	/* "deer" is one of the bodies that come with the engine */
	if (strpbrk (self->file, "./\\") == NULL)
	{
		g_autoptr(GPtrArray) folders = _lrg_data_folders ("LRG_CREATURE_PATH", "creatures");
		g_autofree gchar    *name = g_strconcat (self->file, ".person.yaml", NULL);
		guint                i;

		for (i = 0; i < folders->len && file == NULL; i++)
		{
			file = g_build_filename (g_ptr_array_index (folders, i), "bodies", name, NULL);
			if (!g_file_test (file, G_FILE_TEST_IS_REGULAR))
				g_clear_pointer (&file, g_free);
		}
	}
	if (self->wears != NULL)
		self->coming = get_dressed (self, file != NULL ? file : self->file, &error);
	else
		self->coming = get_shared (file != NULL ? file : self->file, &error);
	if (self->coming != NULL)
		_lrg_person_begin_build (self->coming);
	else
	{
		g_warning ("person: %s", error->message);
		self->tried = TRUE;
	}
}

static gboolean
ensure_body (LrgPersonComponent *self,
             gboolean            wait)
{
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(GError)  error = NULL;
	const gchar       *motion;
	guint              i;

	if (self->person != NULL)
		return TRUE;
	if (self->tried || self->file == NULL || entity == NULL)
		return FALSE;
	begin_body (self);
	if (self->coming == NULL || (!wait && _lrg_person_is_building (self->coming)))
		return FALSE;
	self->tried = TRUE;
	self->person = (LrgPerson *) g_steal_pointer (&self->coming);
	if (!lrg_person_build (self->person, &error))
	{
		g_warning ("person: %s", error->message);
		g_clear_object (&self->person);
		return FALSE;
	}
	self->rig = lrg_person_get_rig (self->person);
	self->skeleton = lrg_rig_create_skeleton (self->rig);
	self->n_bones = lrg_rig_get_n_bones (self->rig);
	self->local = g_new0 (LrgBonePose, self->n_bones);
	self->world = g_new0 (LrgBonePose, self->n_bones);
	self->palette = g_new0 (gfloat, (gsize) self->n_bones * 16);
	for (i = 0; i < N_FACE_BONES; i++)
		self->bone[i] = lrg_rig_find_bone (self->rig, bone_names[i]);

	motion = lrg_person_get_motion_path (self->person);
	if (motion != NULL)
	{
		self->graph = lrg_anim_graph_new_from_file (motion, &error);
		if (self->graph != NULL && !lrg_anim_graph_resolve_clips (self->graph, &error))
			g_clear_object (&self->graph);
		if (self->graph == NULL)
			g_warning ("person: %s", error->message);
		else
		{
			self->has_speed = graph_has (self->graph, "speed", LRG_ANIM_PARAMETER_FLOAT);
			self->has_turn = graph_has (self->graph, "turn", LRG_ANIM_PARAMETER_FLOAT);
			self->has_seated = graph_has (self->graph, "seated", LRG_ANIM_PARAMETER_BOOL);
			self->has_speaking = graph_has (self->graph, "speaking", LRG_ANIM_PARAMETER_BOOL);
			lrg_anim_graph_start (self->graph);
			for (i = 1; i < lrg_anim_graph_get_layer_count (self->graph); i++)
				lrg_animation_layer_set_weight (lrg_anim_graph_get_layer (self->graph, i), 0.0f);
		}
	}
	if (self->model == NULL)
	{
		g_autoptr(LrgSkinnedModelComponent) model = lrg_skinned_model_component_new ();

		g_object_set (model, "gpu-skinning", TRUE, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (model));
		self->model = model;     /* the entity keeps it */
		g_object_add_weak_pointer (G_OBJECT (model), (gpointer *) &self->model);
	}
	lrg_skinned_model_component_set_skeleton (self->model, self->skeleton);
	return TRUE;
}

/* The model of a level, made at the first time it is wanted. */
static gboolean
ensure_level (LrgPersonComponent *self,
              guint               level)
{
	g_autoptr(GrlModel)  model = NULL;
	g_autoptr(GPtrArray) none = NULL;
	g_autoptr(GError)    error = NULL;

	if (self->levels[level] != NULL)
		return TRUE;
	if (self->level_failed[level])
		return FALSE;
	model = lrg_person_create_model (self->person, level, &self->parts[level], &error);
	if (model == NULL)
	{
		g_warning ("person: %s", error->message);
		self->level_failed[level] = TRUE;
		return FALSE;
	}
	none = g_ptr_array_new ();
	self->levels[level] = lrg_model_animator_new (model, none);
	return self->levels[level] != NULL;
}

static LrgMaterial *
part_material (LrgPersonComponent *self,
               guint               part)
{
	LrgMaterial *own = self->own_materials != NULL && part < self->own_materials->len ? g_ptr_array_index (self->own_materials, part) : NULL;

	return own != NULL ? own : lrg_person_get_part_material (self->person, part);
}

static void
show_level (LrgPersonComponent *self,
            guint               level)
{
	guint i;

	if (self->level == (gint) level)
		return;
	lrg_skinned_model_component_set_animator (self->model, self->levels[level]);
	for (i = 0; i < MAX (self->parts[level]->len, lrg_skinned_model_component_get_n_submesh_materials (self->model)); i++)
		lrg_skinned_model_component_set_submesh_material (
			self->model, i,
			i < self->parts[level]->len
				? part_material (self, g_array_index (self->parts[level], guint, i)) : NULL);
	self->level = (gint) level;
	/* mirrors show the simplest */
	if (ensure_level (self, LRG_PERSON_LEVELS - 1))
	{
		const GArray         *parts = self->parts[LRG_PERSON_LEVELS - 1];
		g_autoptr(GPtrArray)  materials = g_ptr_array_new_with_free_func (g_object_unref);

		for (i = 0; i < parts->len; i++)
			g_ptr_array_add (materials, g_object_ref (part_material (self, g_array_index (parts, guint, i))));
		_lrg_skinned_model_component_set_stand_in (self->model, lrg_model_animator_get_model (self->levels[LRG_PERSON_LEVELS - 1]),
		                                           materials);
	}
}

/* ==========================================================================
 * Where the body is
 * ========================================================================== */

/* An entity of that name: below ours, below our parent, in our family,
 * or anywhere. */
static LrgEntity3D *
find_entity (LrgPersonComponent *self,
             const gchar        *name)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D  *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_auto(GStrv) path = NULL;
	LrgEntity3D *found;
	guint        i;

	if (world == NULL || name == NULL || *name == '\0')
		return NULL;
	/* "Car/Seat" is the Seat of the Car */
	path = g_strsplit (name, "/", -1);
	found = lrg_world3d_find_by_name (world, path[0]);
	for (i = 1; found != NULL && path[i] != NULL; i++)
		found = lrg_entity3d_find_child (found, path[i], TRUE);
	return found;
}

/* The vehicle that is driven, or NULL. */
static LrgMotorVehicleComponent *
find_driven (LrgPersonComponent *self)
{
	LrgEntity3D *car = self->drives != NULL ? find_entity (self, self->drives) : NULL;

	return car != NULL ? (LrgMotorVehicleComponent *) lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT) : NULL;
}

/* What was named, or else that part of the vehicle. */
static LrgEntity3D *
find_place (LrgPersonComponent *self,
            const gchar        *name,
            const gchar        *part)
{
	LrgEntity3D *car;

	if (name != NULL && *name != '\0')
		return find_entity (self, name);
	car = self->drives != NULL ? find_entity (self, self->drives) : NULL;
	return car != NULL ? lrg_entity3d_find_child (car, part, TRUE) : NULL;
}

static void
entity_pose (LrgEntity3D *entity,
             LrgBonePose *pose)
{
	gfloat m[16];

	lrg_entity3d_get_world_matrix (entity, m);
	pose_from_matrix (m, pose);
}

/* Where the root of the body is when its hips are on the seat. */
static gboolean
seat_pose (LrgPersonComponent *self,
           LrgBonePose        *out)
{
	LrgEntity3D *seat = find_place (self, self->seat, "driver");
	const gint   hips = self->bone[BONE_HIPS];
	LrgBonePose  below;

	if (seat == NULL)
		return FALSE;
	entity_pose (seat, out);
	lrg_bone_pose_set_identity (&below);
	if (hips >= 0)
	{
		guint             n;
		const LrgRigBone *bones = _lrg_rig_get_bones (self->rig, &n);

		below.position_x = -bones[hips].at[0];
		below.position_y = -bones[hips].at[1];
		below.position_z = -bones[hips].at[2];
	}
	pose_compose (out, &below, out);
	return TRUE;
}

static void
update_root (LrgPersonComponent *self,
             LrgEntity3D        *entity,
             gfloat              delta)
{
	const gfloat before[3] = { self->root.position_x, self->root.position_y, self->root.position_z };
	LrgBonePose home, seat, back;
	gfloat      way[3], ahead[3] = { 1.0f, 0.0f, 0.0f }, heading, far, step;
	gboolean    sits;

	entity_pose (entity, &home);
	sits = seat_pose (self, &seat);
	if (sits && !self->sits)
		self->from = self->has_last ? self->root : home;
	if (!sits && self->sits)
	{
		/* the way out begins where the body is now */
		pose_inverse (&home, &back);
		pose_compose (&back, &self->root, &self->out_of);
	}
	self->sits = sits;
	step = delta / MAX (self->seat_time, 1e-3f);
	self->seated = CLAMP (self->seated + (sits ? step : -step), 0.0f, 1.0f);
	if (sits && !self->has_last)
		self->seated = 1.0f;     /* it was made sitting */

	if (sits)
	{
		pose_mix (&self->from, &seat, ease (self->seated * 1.5f - 0.35f), &self->root);
	}
	else if (self->seated > 0.0f)
	{
		pose_compose (&home, &self->out_of, &seat);
		pose_mix (&home, &seat, ease (self->seated * 1.5f - 0.15f), &self->root);
	}
	else
		self->root = home;

	if (delta > 1e-5f)
	{
		self->way[0] = self->has_last ? (self->root.position_x - before[0]) / delta : 0.0f;
		self->way[1] = self->has_last ? (self->root.position_y - before[1]) / delta : 0.0f;
		self->way[2] = self->has_last ? (self->root.position_z - before[2]) / delta : 0.0f;
	}

	/* what the legs have to do */
	quat_rotate (&home.rotation_x, ahead, ahead);
	heading = atan2f (-ahead[2], ahead[0]);
	way[0] = home.position_x - self->last[0];
	way[1] = home.position_y - self->last[1];
	way[2] = home.position_z - self->last[2];
	far = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	if (!self->has_last || far > 2.0f)
	{
		/* it was put somewhere */
		self->speed = 0.0f;
		self->turning = 0.0f;
		self->swings_fresh = FALSE;
		memset (self->way, 0, sizeof self->way);
	}
	else if (delta > 1e-5f)
	{
		const gfloat now = self->seated > 0.0f ? 0.0f : (way[0] * ahead[0] + way[1] * ahead[1] + way[2] * ahead[2]) / delta;
		const gfloat turned = remainderf (heading - self->last_heading, 2.0f * (gfloat) G_PI) / delta;

		self->speed += (now - self->speed) * follow (delta, 0.18f);
		self->turning += (turned - self->turning) * follow (delta, 0.25f);
	}
	memcpy (self->last, &home.position_x, sizeof self->last);
	self->last_heading = heading;
	self->has_last = TRUE;
}

/* ==========================================================================
 * Head, eyes and mouth
 * ========================================================================== */

static void
turn_bone (LrgPersonComponent *self,
           gint                bone,
           gfloat              x,
           gfloat              y,
           gfloat              z)
{
	const gfloat degrees[3] = { x, y, z };
	gfloat       q[4];

	if (bone < 0)
		return;
	quat_from_turn (degrees, q);
	quat_mul (&self->local[bone].rotation_x, q, &self->local[bone].rotation_x);
}

/* Millimetres, in the space of the head. */
static void
move_bone (LrgPersonComponent *self,
           gint                bone,
           gfloat              x,
           gfloat              y,
           gfloat              z)
{
	if (bone < 0)
		return;
	self->local[bone].position_x += x * 0.001f;
	self->local[bone].position_y += y * 0.001f;
	self->local[bone].position_z += z * 0.001f;
}

/* Bones that were pushed give way and swing back within half a second. */
static void
update_pushes (LrgPersonComponent *self,
               gfloat              delta)
{
	guint i;
	guint k;

	for (i = self->pushes != NULL ? self->pushes->len : 0; i-- > 0;)
	{
		Push  *push = &g_array_index (self->pushes, Push, i);
		gfloat left = 0.0f;
		gfloat time;

		for (time = delta; time > 0.0f; time -= 1.0f / 240.0f)
		{
			const gfloat h = MIN (time, 1.0f / 240.0f);

			for (k = 0; k < 3; k++)
			{
				push->spin[k] += (-110.0f * push->turn[k] - 13.0f * push->spin[k]) * h;
				push->turn[k] += push->spin[k] * h;
			}
		}
		for (k = 0; k < 3; k++)
			left += fabsf (push->turn[k]) + 0.1f * fabsf (push->spin[k]);
		turn_bone (self, (gint) push->bone, push->turn[0], push->turn[1], push->turn[2]);
		if (left < 0.02f)
			g_array_remove_index_fast (self->pushes, i);
	}
}

/* Yaw and pitch from the chest's straight ahead to the thing looked at. */
static gboolean
find_gaze (LrgPersonComponent *self,
           gfloat             *out)
{
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D       *thing = find_entity (self, self->look_at);
	LrgComponent      *other;
	const LrgBonePose *head;
	gfloat             at[3], way[3], back[4];
	gint               parent;
	guint              n;

	if (thing == NULL || thing == entity || self->bone[BONE_HEAD] < 0)
		return FALSE;
	other = lrg_entity3d_get_component (thing, LRG_TYPE_PERSON_COMPONENT);
	if (other == NULL || !lrg_person_component_get_bone_position (LRG_PERSON_COMPONENT (other), "head", at))
	{
		LrgBonePose pose;

		entity_pose (thing, &pose);
		memcpy (at, &pose.position_x, sizeof at);
		at[1] += self->look_height;
	}
	else
		at[1] += 0.09f;     /* the eyes are above the joint of the skull */
	head = &self->world[self->bone[BONE_HEAD]];
	way[0] = at[0] - self->root.position_x;
	way[1] = at[1] - self->root.position_y;
	way[2] = at[2] - self->root.position_z;
	quat_conjugate (&self->root.rotation_x, back);
	quat_rotate (back, way, way);
	way[0] -= head->position_x;
	way[1] -= head->position_y + 0.09f;
	way[2] -= head->position_z;
	parent = self->bone[BONE_NECK] >= 0 ? _lrg_rig_get_bones (self->rig, &n)[self->bone[BONE_NECK]].parent : -1;
	if (parent >= 0)
	{
		quat_conjugate (&self->world[parent].rotation_x, back);
		quat_rotate (back, way, way);
	}
	out[0] = atan2f (-way[2], way[0]) * 180.0f / (gfloat) G_PI;
	out[1] = atan2f (way[1], hypotf (way[0], way[2])) * 180.0f / (gfloat) G_PI;
	/* nobody looks through the back of the head */
	return fabsf (out[0]) < 115.0f;
}

static void
update_gaze (LrgPersonComponent *self,
             gfloat              delta)
{
	gfloat   want[2] = { 0.0f, 0.0f }, eyes[2];
	gboolean sees = self->look_weight > 0.0f && find_gaze (self, want);
	guint    i;

	self->attention += ((sees ? self->look_weight : 0.0f) - self->attention) * follow (delta, 0.5f);
	self->dart_left -= delta;
	if (self->dart_left <= 0.0f)
	{
		/* eyes never rest: small jumps on a face, larger ones into the air */
		const gdouble far = sees ? 1.6 : 6.0;

		self->dart[0] = (gfloat) g_rand_double_range (self->random, -far, far);
		self->dart[1] = (gfloat) g_rand_double_range (self->random, -far * 0.5, far * 0.4);
		self->dart_left = (gfloat) g_rand_double_range (self->random, sees ? 0.35 : 0.7, sees ? 1.6 : 3.0);
	}
	want[0] = CLAMP (want[0], -85.0f, 85.0f);
	want[1] = CLAMP (want[1], -40.0f, 40.0f);
	for (i = 0; i < 2; i++)
	{
		self->gaze[i] += ((sees ? want[i] : 0.0f) - self->gaze[i]) * follow (delta, 0.10f);
		/* the head comes after, and leaves the last bit to the eyes */
		self->head_way[i] += ((sees ? want[i] * 0.82f : 0.0f) - self->head_way[i]) * follow (delta, 0.55f);
	}
	turn_bone (self, self->bone[BONE_NECK], 0.0f, self->head_way[0] * 0.38f * self->attention,
	           self->head_way[1] * 0.35f * self->attention);
	turn_bone (self, self->bone[BONE_HEAD], 0.0f, self->head_way[0] * 0.62f * self->attention,
	           self->head_way[1] * 0.65f * self->attention);
	for (i = 0; i < 2; i++)
		eyes[i] = CLAMP ((self->gaze[i] - self->head_way[i]) * self->attention + self->dart[i], i == 0 ? -32.0f : -22.0f,
		                 i == 0 ? 32.0f : 18.0f);
	turn_bone (self, self->bone[BONE_EYE_L], 0.0f, eyes[0] - 1.0f * self->attention, eyes[1]);
	turn_bone (self, self->bone[BONE_EYE_R], 0.0f, eyes[0] + 1.0f * self->attention, eyes[1]);
	/* the upper lid goes with the eye, the lower one a little */
	turn_bone (self, self->bone[BONE_LID_UP_L], 0.0f, 0.0f, eyes[1] * 0.75f);
	turn_bone (self, self->bone[BONE_LID_UP_R], 0.0f, 0.0f, eyes[1] * 0.75f);
	turn_bone (self, self->bone[BONE_LID_LOW_L], 0.0f, 0.0f, eyes[1] * 0.35f);
	turn_bone (self, self->bone[BONE_LID_LOW_R], 0.0f, 0.0f, eyes[1] * 0.35f);
}

/* What the mouth does for a letter; FALSE for one that does nothing. */
static gboolean
mouth_of (gunichar  c,
          Mouth    *out)
{
	static const struct { const gchar *letters; Mouth mouth; } shapes[] = {
		{ "a",       { 0.85f, 0.00f, 0.25f, 0.0f } },
		{ "e",       { 0.50f, 0.00f, 0.60f, 0.0f } },
		{ "iy",      { 0.32f, 0.00f, 0.80f, 0.0f } },
		{ "o",       { 0.65f, 0.80f, 0.00f, 0.0f } },
		{ "uw",      { 0.32f, 1.00f, 0.00f, 0.0f } },
		{ "mbp",     { 0.00f, 0.15f, 0.00f, 1.0f } },
		{ "fv",      { 0.10f, 0.00f, 0.20f, 0.6f } },
		{ "lnthd",   { 0.30f, 0.00f, 0.30f, 0.0f } },
		{ "szcxj",   { 0.12f, 0.10f, 0.50f, 0.0f } },
		{ "rkgq",    { 0.28f, 0.25f, 0.15f, 0.0f } }
	};
	guint  i;
	gchar *plain;
	gchar  letter;

	/* without accents */
	{
		gchar    utf8[8] = { 0 };
		gint     n = g_unichar_to_utf8 (g_unichar_tolower (c), utf8);

		plain = g_utf8_normalize (utf8, n, G_NORMALIZE_NFD);
	}
	letter = plain != NULL ? plain[0] : '\0';
	g_free (plain);
	for (i = 0; letter != '\0' && i < G_N_ELEMENTS (shapes); i++)
		if (strchr (shapes[i].letters, letter) != NULL)
		{
			*out = shapes[i].mouth;
			return TRUE;
		}
	return FALSE;
}

static void
update_mouth (LrgPersonComponent *self,
              gfloat              delta)
{
	Mouth want = { 0 };
	guint i;

	if (self->words->len > 0)
	{
		const gfloat at = self->speech_time / self->speech_length * (gfloat) self->words->len;

		self->speech_time += delta;
		if (self->speech_time >= self->speech_length)
			g_array_set_size (self->words, 0);
		else
			want = g_array_index (self->words, Mouth, MIN ((guint) at, self->words->len - 1));
	}
	for (i = 0; i < 4; i++)
	{
		gfloat *now = (gfloat *) &self->mouth + i;

		/* lips close faster than a jaw opens */
		*now += (((const gfloat *) &want)[i] - *now) * follow (delta, i == 3 ? 0.06f : 0.11f);
	}
}

static void
update_face (LrgPersonComponent *self,
             gfloat              delta)
{
	const Face  *want = &faces[self->expression];
	const Mouth *m = &self->mouth;
	Face        *f = &self->face;
	gfloat       lid, low, open;
	guint        i;

	for (i = 0; i < sizeof (Face) / sizeof (gfloat); i++)
	{
		gfloat *now = (gfloat *) f + i;

		*now += (((const gfloat *) want)[i] * self->expression_weight - *now) * follow (delta, 0.35f);
	}

	/* a blink: shut in 70 ms, open in 150 */
	self->blink_left -= delta;
	if (self->blink_left <= 0.0f)
	{
		self->blink = 0.0f;
		self->blink_left = (gfloat) g_rand_double_range (self->random, 1.8, 5.5);
		if (g_rand_double (self->random) < 0.15)
			self->blink_left = 0.35f;    /* twice */
	}
	self->blink = MIN (self->blink + delta, 1.0f);
	lid = self->blink < 0.07f ? self->blink / 0.07f : 1.0f - ease ((self->blink - 0.07f) / 0.15f);
	low = MAX (lid * 0.8f, f->lid_low);
	lid = MAX (lid, f->lid + (1.0f - f->lid) * MAX (lid, 0.0f));
	for (i = 0; i < 2; i++)
	{
		const gfloat side = i == 0 ? -1.0f : 1.0f;     /* left is -z */

		turn_bone (self, self->bone[BONE_LID_UP_L + i], 0.0f, 0.0f, -self->lid_closed * lid);
		turn_bone (self, self->bone[BONE_LID_LOW_L + i], 0.0f, 0.0f, self->lid_closed * 0.22f * low);
		move_bone (self, self->bone[BONE_BROW_IN_L + i], 0.0f, f->brow_in, -side * f->brow_close);
		move_bone (self, self->bone[BONE_BROW_OUT_L + i], 0.0f, f->brow_out, 0.0f);
		move_bone (self, self->bone[BONE_CHEEK_L + i], 0.0f, f->cheek, side * 0.3f * f->cheek);
		move_bone (self, self->bone[BONE_CORNER_L + i], -0.35f * (f->corner_out + 2.5f * m->wide) + 3.0f * m->round,
		           f->corner_up - 1.5f * m->open, side * (f->corner_out + 2.5f * m->wide - 5.0f * m->round));
	}
	open = MAX (f->open, m->open) * (1.0f - m->press);
	turn_bone (self, self->bone[BONE_JAW], 0.0f, 0.0f, -self->jaw_open * open + self->jaw_rest);
	move_bone (self, self->bone[BONE_LIP_UP], 2.5f * m->round, 0.9f * m->open - 0.8f * m->press, 0.0f);
	move_bone (self, self->bone[BONE_LIP_LOW], 2.5f * m->round - 0.6f * m->press, 0.8f * m->press, 0.0f);
}

/* ==========================================================================
 * In a crash
 * ========================================================================== */

/* Who the car says that sits where this one does, and the space of the car. */
static LrgOccupant *
find_occupant (LrgPersonComponent        *self,
               LrgBonePose               *car_pose,
               LrgMotorVehicleComponent **out_car,
               LrgOccupantSeat           *out_seat)
{
	LrgEntity3D              *seat = self->sits ? find_place (self, self->seat, "driver") : NULL, *up;
	LrgMotorVehicleComponent *car = NULL;
	LrgOccupant              *best = NULL;
	LrgBonePose               back, place;
	gdouble                   nearest = 0.3;
	guint                     i;

	for (up = seat; up != NULL && car == NULL; up = lrg_entity3d_get_parent (up))
		car = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (up, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	if (car == NULL)
		return NULL;
	entity_pose (lrg_component_get_entity (LRG_COMPONENT (car)), car_pose);
	entity_pose (seat, &place);
	pose_inverse (car_pose, &back);
	pose_compose (&back, &place, &place);
	/* a seat is known by where it is */
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		LrgOccupant    *is = lrg_motor_vehicle_component_get_occupant (car, (LrgOccupantSeat) i);
		LrgOccupantSpec spec;
		gdouble         far_off;

		if (is == NULL)
			continue;
		lrg_occupant_get_spec (is, &spec);
		far_off = fabs (spec.hip[0] - (gdouble) place.position_x) + fabs (spec.hip[1] - (gdouble) place.position_y) + fabs (spec.hip[2] - (gdouble) place.position_z);
		if (far_off < nearest)
		{
			nearest = far_off;
			best = is;
			*out_seat = (LrgOccupantSeat) i;
		}
	}
	*out_car = best != NULL ? car : NULL;
	return best;
}

/* Turns a bone and all that hangs on it by @share of @turn, given in the space of the body. */
static void
turn_in_body (LrgPersonComponent *self,
              gint                bone,
              const gfloat       *turn,
              gfloat              share)
{
	static const gfloat still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat              by[4], up[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, back[4];
	guint               n;
	gint                parent;

	if (bone < 0)
		return;
	quat_mix (still, turn, share, by);
	parent = _lrg_rig_get_bones (self->rig, &n)[bone].parent;
	if (parent >= 0)
		memcpy (up, &self->world[parent].rotation_x, sizeof up);
	quat_conjugate (up, back);
	quat_mul (by, up, by);
	quat_mul (back, by, by);
	quat_mul (by, &self->local[bone].rotation_x, &self->local[bone].rotation_x);
	_lrg_rig_to_world (self->rig, self->local, self->world, (guint) bone);
}

/* From one point to another, as a direction in the space of the body. */
static void
aim_in_body (const LrgBonePose *car,
             const gdouble     *from,
             const gdouble     *to,
             gfloat            *out)
{
	gfloat size = 0.0f;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		out[k] = (gfloat) (to[k] - from[k]);
		size += out[k] * out[k];
	}
	for (k = 0; k < 3; k++)
		out[k] /= MAX (sqrtf (size), 1e-6f);
	quat_rotate (&car->rotation_x, out, out);
}

/* From one to another, all places of them. */
static void
mix_places (LrgOccupantReading       *a,
            const LrgOccupantReading *b,
            gdouble                   t)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		a->pelvis[k] += t * (b->pelvis[k] - a->pelvis[k]);
		a->chest[k] += t * (b->chest[k] - a->chest[k]);
		a->neck[k] += t * (b->neck[k] - a->neck[k]);
		a->head[k] += t * (b->head[k] - a->head[k]);
	}
	for (k = 0; k < 6; k++)
		a->hands[k] += t * (b->hands[k] - a->hands[k]);
}

/* The car crashes, or has crashed: hips, back and head are where it threw them, the feet
 * stay on the floor, and hands that were torn off the wheel fly. */
static void
update_thrown (LrgPersonComponent *self,
               gfloat              delta)
{
	static const gchar *const feet[2] = { "foot.L", "foot.R" }, *const hands[2] = { "hand.L", "hand.R" };
	LrgBonePose               car, inverse, stood[2], lay[2];
	LrgOccupantSpec           spec;
	LrgOccupant              *is;
	LrgOccupantReading        now, rest;
	gfloat                    from[3], to[3], lean[4], nod[4], back[4], moved[3], stood_back[3] = { 0.0f, 1.0f, 0.0f };
	gint                      hips = self->bone[BONE_HIPS], spine, chest, limb, parent;
	guint                     n, i, k;
	const LrgRigBone         *bones = _lrg_rig_get_bones (self->rig, &n);
	LrgMotorVehicleComponent *in = NULL;
	LrgOccupantSeat           on = LRG_OCCUPANT_SEAT_DRIVER;

	is = find_occupant (self, &car, &in, &on);
	if (in != self->belted_in || on != self->belted_on)
	{
		if (self->belted_in != NULL)
			_lrg_motor_vehicle_component_seat (self->belted_in, self->belted_on, NULL);
		g_set_weak_pointer (&self->belted_in, in);
		self->belted_on = on;
	}
	if (in != NULL)
	{
		_lrg_motor_vehicle_component_seat (in, on, self);
		(void) _lrg_motor_vehicle_component_read_seat (in, on, &now);
	}
	if (is == NULL || hips < 0)
	{
		self->throws = self->torn[0] = self->torn[1] = 0.0f;
		return;
	}
	_lrg_occupant_read_rest (is, &rest);
	if (now.moves || now.thrown)
	{
		self->throws = 1.0f;
		self->thrown = now;
	}
	else
	{
		/* they sit up again, over a while */
		self->throws = MAX (0.0f, self->throws - delta / 0.8f);
		for (i = 0; i < 2; i++)
			self->torn[i] = MAX (0.0f, self->torn[i] - delta / 0.6f);
		if (self->throws <= 0.0f)
			return;
		now = self->thrown;
		now.holds[0] = now.holds[1] = TRUE;
		mix_places (&now, &rest, 1.0 - (gdouble) ease (self->throws));
	}
	lrg_occupant_get_spec (is, &spec);
	pose_inverse (&self->root, &inverse);
	pose_compose (&inverse, &car, &car);       /* from the car to the body */
	for (i = 0; i < 2; i++)
	{
		limb = _lrg_rig_find_limb (self->rig, feet[i]);
		if (limb >= 0)
			stood[i] = self->world[g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb).bones[2]];
		limb = _lrg_rig_find_limb (self->rig, hands[i]);
		if (limb >= 0)
			lay[i] = self->world[g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb).bones[2]];
	}

	for (k = 0; k < 3; k++)
		moved[k] = (gfloat) (now.pelvis[k] - rest.pelvis[k]);
	quat_rotate (&car.rotation_x, moved, moved);
	parent = bones[hips].parent;
	if (parent >= 0)
	{
		quat_conjugate (&self->world[parent].rotation_x, back);
		quat_rotate (back, moved, moved);
	}
	self->local[hips].position_x += moved[0];
	self->local[hips].position_y += moved[1];
	self->local[hips].position_z += moved[2];
	_lrg_rig_to_world (self->rig, self->local, self->world, (guint) hips);

	/* a back bends all along */
	aim_in_body (&car, rest.pelvis, rest.chest, from);
	aim_in_body (&car, now.pelvis, now.chest, to);
	quat_between (from, to, lean);
	chest = self->bone[BONE_NECK] >= 0 ? bones[self->bone[BONE_NECK]].parent : -1;
	spine = chest >= 0 ? bones[chest].parent : -1;
	if (spine >= 0)
	{
		gfloat size = 0.0f;

		for (k = 0; k < 3; k++)
		{
			stood_back[k] = (&self->world[self->bone[BONE_NECK]].position_x)[k] - (&self->world[spine].position_x)[k];
			size += stood_back[k] * stood_back[k];
		}
		for (k = 0; k < 3; k++)
			stood_back[k] /= MAX (sqrtf (size), 1e-6f);
	}
	turn_in_body (self, hips, lean, 0.25f);
	turn_in_body (self, spine != hips ? spine : -1, lean, 0.40f);
	turn_in_body (self, chest != hips ? chest : -1, lean, 0.35f);
	/* bent like this it does not reach as far as a stiff one */
	for (i = 0; i < 2 && spine >= 0 && self->bone[BONE_NECK] >= 0; i++)
	{
		const LrgBonePose *low = &self->world[spine], *high = &self->world[self->bone[BONE_NECK]];
		gfloat             is_at[3], size = 0.0f, more[4];

		for (k = 0; k < 3; k++)
		{
			is_at[k] = (&high->position_x)[k] - (&low->position_x)[k];
			size += is_at[k] * is_at[k];
		}
		for (k = 0; k < 3; k++)
			is_at[k] /= MAX (sqrtf (size), 1e-6f);
		/* from where the back begins to the neck, turned as the whole */
		quat_rotate (lean, stood_back, to);
		quat_between (is_at, to, more);
		turn_in_body (self, spine, more, 1.0f);
	}
	/* and the head goes on by itself */
	aim_in_body (&car, rest.neck, rest.head, from);
	quat_rotate (lean, from, from);
	aim_in_body (&car, now.neck, now.head, to);
	quat_between (from, to, nod);
	turn_in_body (self, self->bone[BONE_NECK], nod, 0.5f);
	turn_in_body (self, self->bone[BONE_HEAD], nod, 0.5f);

	for (i = 0; i < 2; i++)
	{
		limb = _lrg_rig_find_limb (self->rig, feet[i]);
		if (limb >= 0)
			_lrg_rig_reach (self->rig, (guint) limb, &stood[i].position_x, NULL, &stood[i].rotation_x, 1.0f, self->local, self->world);
	}
	for (i = 0; i < 2; i++)
	{
		const LrgRigLimb *arm;
		gfloat            at[3], way[3], size = 0.0f;

		gfloat            share = 0.0f;

		limb = _lrg_rig_find_limb (self->rig, hands[i]);
		self->torn[i] = now.holds[i] ? MAX (0.0f, self->torn[i] - delta / 0.6f) : MIN (1.0f, self->torn[i] + delta / 0.04f);
		if (limb < 0 || (spec.has_wheel && self->torn[i] <= 0.0f))
			continue;
		arm = &g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb);
		for (k = 0; k < 3; k++)
			at[k] = (gfloat) now.hands[3 * i + k];
		quat_rotate (&car.rotation_x, at, at);
		for (k = 0; k < 3; k++)
		{
			at[k] += (&car.position_x)[k];
			way[k] = at[k] - (&self->world[arm->bones[0]].position_x)[k];
			size += way[k] * way[k];
		}
		/* the wrist is before the palm */
		for (k = 0; k < 3; k++)
			at[k] -= 0.075f * way[k] / MAX (sqrtf (size), 1e-6f);
		if (!spec.has_wheel)
		{
			/* they lay somewhere, not quite where the dummy has them: within a hand's
			 * breadth of its way they come to its place, which the dashboard stops */
			for (k = 0; k < 3; k++)
				share += (gfloat) ((now.hands[3 * i + k] - rest.hands[3 * i + k]) * (now.hands[3 * i + k] - rest.hands[3 * i + k]));
			share = ease (MIN (1.0f, sqrtf (share) / 0.1f));
			for (k = 0; k < 3; k++)
				at[k] = (&lay[i].position_x)[k] + share * (at[k] - (&lay[i].position_x)[k]);
		}
		_lrg_rig_reach (self->rig, (guint) limb, at, NULL, NULL, spec.has_wheel ? ease (self->torn[i]) : 1.0f, self->local, self->world);
	}
}

/* ==========================================================================
 * Hands on the wheel
 * ========================================================================== */

static void
turn_wheel (LrgPersonComponent *self,
            LrgEntity3D        *wheel)
{
	/* seen by the driver, against the column, right is clockwise */
	const gfloat half = -self->steering * (gfloat) G_PI / 360.0f;
	const gfloat spin[4] = { 0.0f, sinf (half), 0.0f, cosf (half) };
	gfloat       q[4];

	if (self->wheel_known != wheel)
	{
		self->wheel_known = wheel;
		lrg_entity3d_get_rotation (wheel, self->wheel_turn);
	}
	quat_mul (self->wheel_turn, spin, q);
	lrg_entity3d_set_rotation (wheel, q);
}

/* Turns a hand whose fingers point along @rest so that they point along @want and its
 * palm looks to @back as well as it can.  @s: -1 for the left one. */
static void
turn_hand (const gfloat *rest,
           const gfloat *want,
           gfloat        s,
           const gfloat *back,
           gfloat       *q)
{
	gfloat palm[3] = { 0.0f, 0.0f, -s };         /* at rest the palm looks to the thigh */
	gfloat to[3], r[4], c, d;
	guint  k;

	quat_between (rest, want, q);
	quat_rotate (q, palm, palm);
	/* turn it about the fingers until it looks there */
	d = back[0] * want[0] + back[1] * want[1] + back[2] * want[2];
	for (k = 0; k < 3; k++)
		to[k] = back[k] - want[k] * d;
	c = palm[0] * to[0] + palm[1] * to[1] + palm[2] * to[2];
	d = (palm[1] * to[2] - palm[2] * to[1]) * want[0] + (palm[2] * to[0] - palm[0] * to[2]) * want[1] +
	    (palm[0] * to[1] - palm[1] * to[0]) * want[2];
	c = 0.5f * atan2f (d, c);
	r[0] = want[0] * sinf (c);
	r[1] = want[1] * sinf (c);
	r[2] = want[2] * sinf (c);
	r[3] = cosf (c);
	quat_mul (r, q, q);
}

/* Lifts the first bone of the index finger until it points at the height of @at, seen along
 * the bar: what bends the finger afterwards turns it about @along and keeps that height. */
static void
lift_index (LrgPersonComponent *self,
            guint               limb,
            const gfloat       *at,
            const gfloat       *along,
            gfloat              weight)
{
	const gint        hand = (gint) g_array_index (self->rig->limbs, LrgRigLimb, limb).bones[2];
	const LrgRigBone *bones;
	guint             n, i, k;

	bones = _lrg_rig_get_bones (self->rig, &n);
	for (i = (guint) hand + 1; i < n; i++)
	{
		const LrgBonePose *pose = &self->world[i];
		gfloat             rest[3], bone[3], flat[3], axis[3], q[4], inverse[4];
		gfloat             up = 0.0f, high = 0.0f, far = 0.0f, size = 0.0f, turn;
		gint               parent = bones[i].parent;

		while (parent > hand)
			parent = bones[parent].parent;
		if (parent != hand || !g_str_has_prefix (bones[i].name, "index"))
			continue;
		for (k = 0; k < 3; k++)
			rest[k] = bones[i].to[k] - bones[i].at[k];
		quat_rotate (&pose->rotation_x, rest, bone);
		for (k = 0; k < 3; k++)
		{
			up += bone[k] * along[k];
			high += (at[k] - (&pose->position_x)[k]) * along[k];
		}
		for (k = 0; k < 3; k++)
		{
			const gfloat d = at[k] - (&pose->position_x)[k] - high * along[k];

			flat[k] = bone[k] - up * along[k];
			size += flat[k] * flat[k];
			far += d * d;
		}
		if (size < 1e-10f || far < 1e-8f)
			return;
		/* as far as a finger goes to the side */
		turn = CLAMP (atan2f (high, sqrtf (far)), -0.5f, 0.5f) - atan2f (up, sqrtf (size));
		turn *= weight * 0.5f;
		for (k = 0; k < 3; k++)
			flat[k] /= sqrtf (size);
		axis[0] = flat[1] * along[2] - flat[2] * along[1];
		axis[1] = flat[2] * along[0] - flat[0] * along[2];
		axis[2] = flat[0] * along[1] - flat[1] * along[0];
		for (k = 0; k < 3; k++)
			q[k] = axis[k] * sinf (turn);
		q[3] = cosf (turn);
		quat_mul (q, &pose->rotation_x, q);
		inverse[0] = -self->world[bones[i].parent].rotation_x;
		inverse[1] = -self->world[bones[i].parent].rotation_y;
		inverse[2] = -self->world[bones[i].parent].rotation_z;
		inverse[3] = self->world[bones[i].parent].rotation_w;
		quat_mul (inverse, q, &self->local[i].rotation_x);
		_lrg_rig_to_world (self->rig, self->local, self->world, i);
		return;
	}
}

/* m: half as thick as a rim is, and as the knob of a lever */
#define RIM_THICK  0.0155f
#define KNOB_THICK 0.022f

/* bits of close_hand(): thumb, index, and so on */
#define ALL_FINGERS  (0x1fu)
#define INDEX_FINGER (1u << 1)

/*
 * Closes a hand around a bar: @at is on its middle line, @along its direction, @thick its
 * radius.  Each joint, from the palm outward, turns about the bar until the bone after it
 * lies against the bar: fingers go round the side that @beyond points to, away from the
 * palm, and the thumb round the other.  So it fits any hand and any way it was held before.
 * @which fingers do.
 */
static void
close_hand (LrgPersonComponent *self,
            guint               limb,
            const gfloat       *at,
            const gfloat       *along,
            const gfloat       *beyond,
            gfloat              thick,
            gfloat              weight,
            guint               which)
{
	static const gchar *const fingers[] = { "thumb", "index", "middle", "ring", "pinky" };
	const LrgRigLimb         *l = &g_array_index (self->rig->limbs, LrgRigLimb, limb);
	const gint                hand = (gint) l->bones[2];
	const LrgRigBone         *bones;
	gfloat                    u[3], v[3], len = 0.0f;
	guint                     n, i, f, k;

	if (weight <= 0.0f)
		return;
	/* the plane across the bar: v is @beyond in it, u = v x along */
	{
		const gfloat d = beyond[0] * along[0] + beyond[1] * along[1] + beyond[2] * along[2];

		for (k = 0; k < 3; k++)
		{
			v[k] = beyond[k] - along[k] * d;
			len += v[k] * v[k];
		}
	}
	if (len < 1e-8f)
		return;
	for (k = 0; k < 3; k++)
		v[k] /= sqrtf (len);
	u[0] = v[1] * along[2] - v[2] * along[1];
	u[1] = v[2] * along[0] - v[0] * along[2];
	u[2] = v[0] * along[1] - v[1] * along[0];

	bones = _lrg_rig_get_bones (self->rig, &n);
	for (i = (guint) hand + 1; i < n; i++)
	{
		const LrgBonePose *pose = &self->world[i];
		gfloat             bone[3], from[2] = { 0.0f, 0.0f }, way[2] = { 0.0f, 0.0f }, rest[3], inverse[4], q[4];
		gfloat             near, far, best = 0.0f, side;
		gint               up = bones[i].parent;
		gboolean           thumb;

		for (f = 0; f < G_N_ELEMENTS (fingers) && !g_str_has_prefix (bones[i].name, fingers[f]); f++)
			;
		while (up > hand)
			up = bones[up].parent;
		if (f == G_N_ELEMENTS (fingers) || up != hand || (which & 1u << f) == 0)
			continue;
		thumb = f == 0;
		for (k = 0; k < 3; k++)
			rest[k] = bones[i].to[k] - bones[i].at[k];
		quat_rotate (&pose->rotation_x, rest, bone);
		for (k = 0; k < 3; k++)
		{
			const gfloat d = (&pose->position_x)[k] - at[k];

			from[0] += d * u[k];
			from[1] += d * v[k];
			way[0] += bone[k] * u[k];
			way[1] += bone[k] * v[k];
		}
		far = sqrtf (from[0] * from[0] + from[1] * from[1]);
		near = thick + CLAMP (bones[i].radius, 0.005f, 0.012f);
		if (far < 1e-5f || way[0] * way[0] + way[1] * way[1] < 1e-10f)
			continue;
		/* Two tangents go from the joint to the bar with the finger's thickness around it.
		 * Which one goes round @beyond depends on the side the palm is at, whose joints are
		 * where the first one is. */
		{
			LrgBonePose *palm = &self->world[hand];
			gfloat       across = 0.0f, middle, lean;

			for (k = 0; k < 3; k++)
				across += ((&palm->position_x)[k] - at[k]) * u[k];
			side = (across > 0.0f ? -1.0f : 1.0f) * (thumb ? -1.0f : 1.0f);
			middle = atan2f (-from[1], -from[0]);
			lean = asinf (MIN (near / far, 1.0f));
			best = remainderf (middle + side * lean - atan2f (way[1], way[0]), 2.0f * (gfloat) G_PI);
		}
		best = CLAMP (best, -1.7f, 1.7f) * weight * 0.5f;
		/* u to v is a turn about u x v, which is -along or along by the hand of the frame */
		{
			const gfloat turn[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };

			for (k = 0; k < 3; k++)
				q[k] = turn[k] * sinf (best);
			q[3] = cosf (best);
		}
		quat_mul (q, &pose->rotation_x, q);
		inverse[0] = -self->world[bones[i].parent].rotation_x;
		inverse[1] = -self->world[bones[i].parent].rotation_y;
		inverse[2] = -self->world[bones[i].parent].rotation_z;
		inverse[3] = self->world[bones[i].parent].rotation_w;
		quat_mul (inverse, q, &self->local[i].rotation_x);
		_lrg_rig_to_world (self->rig, self->local, self->world, i);
	}
}

/*
 * The wheel turns about the y axis of its entity, the column, which points
 * to the driver.  Hands hold it a little below its middle, go
 * with it as far as arms like to, and take hold again after that.
 */
static void
update_hands (LrgPersonComponent *self)
{
	static const gchar *const hands[2] = { "hand.L", "hand.R" };
	LrgEntity3D              *wheel = self->seated > 0.35f && self->sits ? find_place (self, self->wheel, "steering-wheel") : NULL;
	LrgMotorVehicleComponent *car = wheel != NULL ? find_driven (self) : NULL;
	gfloat                    steering = self->steering;
	const gfloat              weight = ease ((self->seated - 0.55f) / 0.4f);
	LrgBonePose               inverse, pose;
	gfloat                    axis[3] = { 0.0f, -1.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f }, side[3], angle, len;
	guint                     i, k, n;
	const LrgRigBone         *bones = _lrg_rig_get_bones (self->rig, &n);

	if (wheel == NULL)
	{
		self->wheel_known = NULL;
		return;
	}
	/* a vehicle turns its wheel itself */
	if (car != NULL)
	{
		self->wheel_known = NULL;
		g_object_get (car, "wheel-angle", &steering, NULL);
	}
	else
		turn_wheel (self, wheel);
	if (weight <= 0.0f)
		return;
	entity_pose (wheel, &pose);
	pose_inverse (&self->root, &inverse);
	pose_compose (&inverse, &pose, &pose);       /* in the space of the body */
	quat_rotate (&pose.rotation_x, axis, axis);
	/* the top of the rim when it is straight */
	{
		const gfloat d = up[0] * axis[0] + up[1] * axis[1] + up[2] * axis[2];

		for (k = 0; k < 3; k++)
			up[k] -= axis[k] * d;
		len = sqrtf (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
		for (k = 0; k < 3; k++)
			up[k] /= MAX (len, 1e-6f);
	}
	side[0] = axis[1] * up[2] - axis[2] * up[1];     /* to the right */
	side[1] = axis[2] * up[0] - axis[0] * up[2];
	side[2] = axis[0] * up[1] - axis[1] * up[0];
	/* an arm goes along for a good quarter of a turn, softly */
	angle = 1.2f * tanhf (steering * (gfloat) G_PI / 180.0f / 1.2f);
	for (i = 0; i < 2; i++)
	{
		const gint        limb = _lrg_rig_find_limb (self->rig, hands[i]);
		const LrgRigLimb *l;
		const gfloat      s = i == 0 ? -1.0f : 1.0f;
		const gfloat      a = angle + s * 1.72f;                 /* from the top, clockwise */
		gfloat            out[3], along[3], target[3], q[4], rest[3], want[3], back[3], c;

		if (limb < 0)
			continue;
		l = &g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb);
		for (k = 0; k < 3; k++)
		{
			out[k] = side[k] * sinf (a) + up[k] * cosf (a);                 /* from the hub to the hand */
			along[k] = (side[k] * cosf (a) - up[k] * sinf (a)) * -s;        /* up along the rim for both */
			rest[k] = bones[l->bones[2]].to[k] - bones[l->bones[2]].at[k];
		}
		/* fingers go past the rim and close around it, the palm to the hub */
		for (k = 0; k < 3; k++)
			want[k] = axis[k] * 0.95f + along[k] * 0.24f - out[k] * 0.12f;
		len = sqrtf (want[0] * want[0] + want[1] * want[1] + want[2] * want[2]);
		c = sqrtf (rest[0] * rest[0] + rest[1] * rest[1] + rest[2] * rest[2]);
		for (k = 0; k < 3; k++)
		{
			want[k] /= len;
			rest[k] /= c;
		}
		for (k = 0; k < 3; k++)
			back[k] = -out[k];
		turn_hand (rest, want, s, back, q);
		/* the wrist is behind the rim by most of the palm, and outside it */
		for (k = 0; k < 3; k++)
			target[k] = (&pose.position_x)[k] + out[k] * (self->wheel_radius + 0.022f) - want[k] * 0.075f;
		_lrg_rig_reach (self->rig, (guint) limb, target, NULL, q, weight * (1.0f - ease (self->torn[i])), self->local, self->world);
		if (car != NULL)
		{
			gfloat rim[3];

			for (k = 0; k < 3; k++)
				rim[k] = (&pose.position_x)[k] + out[k] * self->wheel_radius;
			close_hand (self, (guint) limb, rim, along, axis, RIM_THICK, (1.0f - ease (self->torn[i])) * (i == 1 ? weight * (1.0f - self->levering) : weight), ALL_FINGERS);
		}
	}
}

/* Where an entity is and where its x axis points, in the space of the body. */
static void
place_of (const LrgBonePose *inverse,
          LrgEntity3D       *entity,
          gfloat            *at,
          gfloat            *ahead)
{
	LrgBonePose pose;

	entity_pose (entity, &pose);
	pose_compose (inverse, &pose, &pose);
	at[0] = pose.position_x;
	at[1] = pose.position_y;
	at[2] = pose.position_z;
	ahead[0] = 1.0f;
	ahead[1] = ahead[2] = 0.0f;
	quat_rotate (&pose.rotation_x, ahead, ahead);
}

/* Puts the ball of a foot on a pedal, the sole flat on it. */
static void
press_pedal (LrgPersonComponent *self,
             const gchar        *foot,
             const gfloat       *at,
             const gfloat       *ahead,
             gfloat              weight)
{
	const gint        limb = _lrg_rig_find_limb (self->rig, foot);
	guint             n, k;
	const LrgRigBone *bones = _lrg_rig_get_bones (self->rig, &n);
	const LrgRigLimb *l;
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat            q[4], arm[3], target[3];

	if (limb < 0 || weight <= 0.0f)
		return;
	l = &g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb);
	quat_between (down, ahead, q);           /* the sole looks where the pedal goes */
	for (k = 0; k < 3; k++)
		arm[k] = l->ball[k] - bones[l->bones[2]].at[k];
	quat_rotate (q, arm, arm);
	for (k = 0; k < 3; k++)
		target[k] = at[k] - arm[k];
	_lrg_rig_reach (self->rig, (guint) limb, target, NULL, q, weight, self->local, self->world);
}

/*
 * Feet on the pedals, and the right hand on the lever while it shifts.  A foot goes
 * from one pedal to the other in about a fifth of a second.
 */
static void
update_driver (LrgPersonComponent *self,
               gfloat              delta)
{
	const gfloat              weight = self->sits ? ease ((self->seated - 0.55f) / 0.4f) : 0.0f;
	LrgMotorVehicleComponent *car = weight > 0.0f ? find_driven (self) : NULL;
	LrgMotorVehicle          *vehicle;
	LrgEntity3D              *entity, *throttle, *brake, *clutch, *lever;
	LrgBonePose               inverse;
	gfloat                    pressed[3], at[3], ahead[3];
	gboolean                  shifts = FALSE;
	guint                     k;

	if (car == NULL)
	{
		self->braking = self->clutching = self->levering = 0.0f;
		return;
	}
	entity = lrg_component_get_entity (LRG_COMPONENT (car));
	throttle = lrg_entity3d_find_child (entity, "pedal-throttle", TRUE);
	brake = lrg_entity3d_find_child (entity, "pedal-brake", TRUE);
	clutch = lrg_entity3d_find_child (entity, "pedal-clutch", TRUE);
	lever = lrg_entity3d_find_child (entity, "gear-lever", TRUE);
	vehicle = lrg_motor_vehicle_component_get_vehicle (car);
	g_object_get (car, "throttle", &pressed[0], "brake", &pressed[1], "clutch", &pressed[2], NULL);
	if (vehicle != NULL && lever != NULL)
	{
		LrgGearboxSpec    spec;
		LrgGearboxOutput  gears;

		lrg_gearbox_get_spec (lrg_motor_vehicle_get_gearbox (vehicle), &spec);
		lrg_gearbox_read (lrg_motor_vehicle_get_gearbox (vehicle), &gears);
		shifts = gears.shifting && spec.kind == LRG_GEARBOX_KIND_MANUAL;
	}
	/* who presses both has the foot on the brake */
	self->braking += ((pressed[1] > 0.02f ? 1.0f : pressed[0] > 0.02f ? 0.0f : self->braking) - self->braking) * follow (delta, 0.07f);
	self->clutching += ((pressed[2] > 0.02f || shifts ? 1.0f : 0.0f) - self->clutching) * follow (delta, 0.07f);
	self->levering += ((shifts ? 1.0f : 0.0f) - self->levering) * follow (delta, 0.07f);
	pose_inverse (&self->root, &inverse);

	if (throttle != NULL && brake != NULL)
	{
		const gfloat b = ease (self->braking);
		gfloat       other[3], way[3], len;

		place_of (&inverse, throttle, at, ahead);
		place_of (&inverse, brake, other, way);
		for (k = 0; k < 3; k++)
		{
			at[k] += (other[k] - at[k]) * b;
			ahead[k] += (way[k] - ahead[k]) * b;
		}
		len = sqrtf (ahead[0] * ahead[0] + ahead[1] * ahead[1] + ahead[2] * ahead[2]);
		for (k = 0; k < 3; k++)
		{
			ahead[k] /= MAX (len, 1e-6f);
			at[k] -= ahead[k] * 0.05f * 4.0f * b * (1.0f - b);       /* it leaves the one before it gets to the other */
		}
		press_pedal (self, "foot.R", at, ahead, weight);
	}
	if (clutch != NULL)
	{
		place_of (&inverse, clutch, at, ahead);
		press_pedal (self, "foot.L", at, ahead, weight * self->clutching);
	}
	if (lever != NULL && self->levering > 0.01f)
	{
		const gint        limb = _lrg_rig_find_limb (self->rig, "hand.R");
		guint             n;
		const LrgRigBone *bones = _lrg_rig_get_bones (self->rig, &n);
		const gfloat      want[3] = { 0.8f, -0.6f, 0.0f }, back[3] = { 0.0f, -1.0f, 0.0f };
		gfloat            rest[3], q[4], len = 0.0f;

		if (limb < 0)
			return;
		{
			const LrgRigBone *hand = &bones[g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb).bones[2]];

			for (k = 0; k < 3; k++)
			{
				rest[k] = hand->to[k] - hand->at[k];
				len += rest[k] * rest[k];
			}
		}
		for (k = 0; k < 3; k++)
			rest[k] /= MAX (sqrtf (len), 1e-6f);
		turn_hand (rest, want, 1.0f, back, q);
		place_of (&inverse, lever, at, ahead);
		for (k = 0; k < 3; k++)
			at[k] -= want[k] * 0.075f;       /* the knob is in the palm */
		_lrg_rig_reach (self->rig, (guint) limb, at, NULL, q, weight * ease (self->levering), self->local, self->world);
		{
			const gfloat across[3] = { 0.0f, 0.0f, 1.0f };
			gfloat       knob[3];

			place_of (&inverse, lever, knob, ahead);
			close_hand (self, (guint) limb, knob, across, want, KNOB_THICK, weight * ease (self->levering), ALL_FINGERS);
		}
	}
}

/* A machine that is worked with two levers and no wheel: a hand on the knob of each.  The
 * knob is upright, the fingers go round its front. */
static void
update_levers (LrgPersonComponent *self)
{
	static const gchar *const hands[2] = { "hand.L", "hand.R" }, *const parts[2] = { "lever-left", "lever-right" };
	const gfloat              weight = self->sits ? ease ((self->seated - 0.55f) / 0.4f) : 0.0f;
	LrgEntity3D              *machine = weight > 0.0f && self->drives != NULL ? find_entity (self, self->drives) : NULL;
	LrgBonePose               inverse;
	guint                     i, k, n;
	const LrgRigBone         *bones = _lrg_rig_get_bones (self->rig, &n);

	if (machine == NULL || find_place (self, self->wheel, "steering-wheel") != NULL)
		return;
	pose_inverse (&self->root, &inverse);
	for (i = 0; i < 2; i++)
	{
		LrgEntity3D  *lever = lrg_entity3d_find_child (machine, parts[i], TRUE);
		const gint    limb = _lrg_rig_find_limb (self->rig, hands[i]);
		const gfloat  s = i == 0 ? -1.0f : 1.0f;
		const gfloat  back[3] = { 0.0f, 0.0f, -s };
		LrgBonePose   pose;
		gfloat        knob[3] = { 0.004f, 0.150f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f }, want[3] = { 0.97f, -0.22f, -0.10f * s };
		gfloat        rest[3], target[3], q[4], len = 0.0f, wide = 0.0f;

		if (lever == NULL || limb < 0)
			continue;
		entity_pose (lever, &pose);
		pose_compose (&inverse, &pose, &pose);
		quat_rotate (&pose.rotation_x, knob, knob);
		quat_rotate (&pose.rotation_x, up, up);
		{
			const LrgRigBone *hand = &bones[g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb).bones[2]];

			for (k = 0; k < 3; k++)
			{
				rest[k] = hand->to[k] - hand->at[k];
				len += rest[k] * rest[k];
				wide += want[k] * want[k];
			}
		}
		for (k = 0; k < 3; k++)
		{
			rest[k] /= MAX (sqrtf (len), 1e-6f);
			want[k] /= sqrtf (wide);
			knob[k] += (&pose.position_x)[k];
		}
		turn_hand (rest, want, s, back, q);
		/* the palm lies against the outer side */
		for (k = 0; k < 3; k++)
			target[k] = knob[k] - want[k] * 0.075f - back[k] * (KNOB_THICK + 0.018f);
		_lrg_rig_reach (self->rig, (guint) limb, target, NULL, q, weight, self->local, self->world);
		close_hand (self, (guint) limb, knob, up, want, KNOB_THICK, weight, ALL_FINGERS);
	}
}

/* ==========================================================================
 * Swimming
 * ========================================================================== */

GType
lrg_person_swim_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_PERSON_SWIM_TREAD, "LRG_PERSON_SWIM_TREAD", "tread" },
			{ LRG_PERSON_SWIM_CRAWL, "LRG_PERSON_SWIM_CRAWL", "crawl" },
			{ LRG_PERSON_SWIM_DIVE, "LRG_PERSON_SWIM_DIVE", "dive" },
			{ LRG_PERSON_SWIM_FLOAT, "LRG_PERSON_SWIM_FLOAT", "float" },
			{ LRG_PERSON_SWIM_CLIMB, "LRG_PERSON_SWIM_CLIMB", "climb" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static (g_intern_static_string ("LrgPersonSwim"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* Where hand and foot of a side are in a stroke, as parts of the height: ahead of
 * the chest, up, and away from the middle.  Four places that are gone through
 * smoothly, one after the other. */
static void
swim_place (LrgPersonSwim  style,
            gboolean       foot,
            gfloat         phase,
            gfloat        *out)
{
	static const gfloat tread[4][3] = { { 0.20f, 0.66f, 0.16f }, { 0.22f, 0.64f, 0.30f }, { 0.18f, 0.62f, 0.36f }, { 0.20f, 0.68f, 0.26f } };
	static const gfloat crawl[4][3] = { { 0.06f, 1.18f, 0.08f }, { 0.26f, 0.86f, 0.10f }, { 0.08f, 0.52f, 0.14f }, { -0.14f, 0.92f, 0.26f } };
	static const gfloat dive[4][3] = { { 0.03f, 1.20f, 0.05f }, { 0.08f, 1.00f, 0.38f }, { 0.20f, 0.74f, 0.14f }, { 0.14f, 0.92f, 0.05f } };
	static const gfloat hang[4][3] = { { 0.16f, 0.62f, 0.24f }, { 0.17f, 0.62f, 0.25f }, { 0.18f, 0.61f, 0.26f }, { 0.17f, 0.62f, 0.25f } };
	static const gfloat egg[4][3] = { { 0.16f, 0.14f, 0.08f }, { 0.10f, 0.06f, 0.20f }, { -0.02f, 0.02f, 0.12f }, { 0.04f, 0.10f, 0.06f } };
	static const gfloat frog[4][3] = { { 0.00f, -0.01f, 0.05f }, { 0.10f, 0.22f, 0.12f }, { 0.02f, 0.18f, 0.27f }, { -0.02f, 0.03f, 0.16f } };
	const gfloat      (*way)[3];
	guint               a;
	guint               k;
	gfloat              u;

	if (foot && style == LRG_PERSON_SWIM_CRAWL)
	{
		/* six beats to a stroke */
		out[0] = 0.055f * sinf (6.0f * (gfloat) G_PI * phase);
		out[1] = 0.02f;
		out[2] = 0.05f;
		return;
	}
	if (foot && style == LRG_PERSON_SWIM_FLOAT)
	{
		out[0] = 0.05f;
		out[1] = 0.04f;
		out[2] = 0.09f;
		return;
	}
	if (style == LRG_PERSON_SWIM_CLIMB)
	{
		/* @phase is the height of the edge.  Hands hold on to it and press down
		 * as long as they reach it; then the feet go up on it. */
		if (foot)
		{
			const gfloat up = CLAMP ((0.62f - phase) / 0.25f, 0.0f, 1.0f);

			out[0] = 0.02f + 0.16f * up;
			out[1] = 0.03f + up * MAX (phase, 0.0f);
			out[2] = 0.07f + 0.05f * up;
		}
		else
		{
			out[0] = 0.20f;
			out[1] = CLAMP (phase, 0.42f, 1.15f);
			out[2] = 0.13f;
		}
		return;
	}
	way = foot ? (style == LRG_PERSON_SWIM_TREAD ? egg : frog)
	           : style == LRG_PERSON_SWIM_TREAD ? tread : style == LRG_PERSON_SWIM_CRAWL ? crawl : style == LRG_PERSON_SWIM_DIVE ? dive : hang;
	phase = (phase - floorf (phase)) * 4.0f;
	a = MIN ((guint) phase, 3u);
	u = phase - (gfloat) a;
	/* Catmull and Rom: through the four places without corners */
	for (k = 0; k < 3; k++)
	{
		const gfloat p0 = way[(a + 3) % 4][k], p1 = way[a][k], p2 = way[(a + 1) % 4][k], p3 = way[(a + 2) % 4][k];

		out[k] = p1 + 0.5f * u * (p2 - p0 + u * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + u * (3.0f * (p1 - p2) + p3 - p0)));
	}
}

static void
update_swim (LrgPersonComponent *self,
             gfloat              delta)
{
	static const gchar *const ends[4] = { "hand.L", "hand.R", "foot.L", "foot.R" };
	const LrgRigBone         *bones;
	guint                     n;
	guint                     i;
	gint                      head = self->bone[BONE_HEAD];
	gfloat                    height;

	if (self->swim_share <= 0.0f || self->sits)
	{
		memset (self->swim_rest, 0, sizeof self->swim_rest);
		self->swam = self->swim;
		return;
	}
	bones = _lrg_rig_get_bones (self->rig, &n);
	/* the joint of the head is at nine tenths of the height */
	height = head >= 0 && bones[head].at[1] > 0.1f ? bones[head].at[1] / 0.9f : 1.75f;
	for (i = 0; i < 4; i++)
	{
		const gint   limb = _lrg_rig_find_limb (self->rig, ends[i]);
		const gfloat side = i % 2 == 0 ? -1.0f : 1.0f;
		/* arm after arm, but both at a time in a dive */
		const gfloat other = i % 2 == 1 && self->swim != LRG_PERSON_SWIM_DIVE ? 0.5f : 0.0f;
		gfloat       p[3];
		guint        k;

		if (limb < 0)
			continue;
		/* one knee after the other */
		if (self->swim == LRG_PERSON_SWIM_CLIMB)
			swim_place (self->swim, i >= 2, self->swim_phase + (i == 3 ? 0.25f : 0.0f), p);
		else
			swim_place (self->swim, i >= 2, self->swim_phase + other, p);
		if (i == 3 && self->swim == LRG_PERSON_SWIM_CLIMB && p[1] > self->swim_phase + 0.03f)
			p[1] = self->swim_phase + 0.03f;
		/* from one style into the next without a jerk */
		for (k = 0; k < 3; k++)
		{
			if (self->swam != self->swim)
				self->swim_rest[i][k] = self->swim_last[i][k] - p[k];
			self->swim_rest[i][k] *= expf (-7.0f * MAX (delta, 0.0f));
			p[k] += self->swim_rest[i][k];
			self->swim_last[i][k] = p[k];
		}
		p[0] *= height;
		p[1] *= height;
		p[2] *= height * side;
		_lrg_rig_reach (self->rig, (guint) limb, p, NULL, NULL, self->swim_share, self->local, self->world);
	}
	self->swam = self->swim;
	/* who lies looks ahead */
	if (self->swim == LRG_PERSON_SWIM_CRAWL || self->swim == LRG_PERSON_SWIM_DIVE)
	{
		turn_bone (self, self->bone[BONE_NECK], 0.0f, 0.0f, 22.0f * self->swim_share);
		turn_bone (self, self->bone[BONE_HEAD], 0.0f, 0.0f, 25.0f * self->swim_share);
	}
}

void
lrg_person_component_set_swim (LrgPersonComponent *self,
                               LrgPersonSwim       style,
                               gfloat              phase,
                               gfloat              share)
{
	g_return_if_fail (LRG_IS_PERSON_COMPONENT (self));
	g_return_if_fail ((guint) style <= LRG_PERSON_SWIM_CLIMB);
	self->swim = style;
	/* a height does not start anew at 1, as strokes do */
	self->swim_phase = !isfinite (phase) ? 0.0f : style == LRG_PERSON_SWIM_CLIMB ? CLAMP (phase, 0.0f, 1.2f) : phase - floorf (phase);
	self->swim_share = isfinite (share) ? CLAMP (share, 0.0f, 1.0f) : 0.0f;
}

/* ==========================================================================
 * Chains
 * ========================================================================== */

/* Keeps @p out of the flesh of the collider bones. */
static void
push_out (LrgPersonComponent *self,
          gfloat             *p,
          gfloat              radius)
{
	const LrgRigBone *bones;
	guint             i, k, n;

	bones = _lrg_rig_get_bones (self->rig, &n);
	for (i = 0; i < self->rig->colliders->len; i++)
	{
		const gint         b = g_array_index (self->rig->colliders, gint, i);
		const LrgRigBone  *bone = &bones[b];
		const LrgBonePose *now = &self->world[b];
		gfloat             a[3], e[3], far[3], t = 0.0f, len = 0.0f, d = 0.0f;

		for (k = 0; k < 3; k++)
			far[k] = bone->to[k] - bone->at[k];
		quat_rotate (&now->rotation_x, far, far);
		a[0] = now->position_x;
		a[1] = now->position_y;
		a[2] = now->position_z;
		for (k = 0; k < 3; k++)
		{
			len += far[k] * far[k];
			t += (p[k] - a[k]) * far[k];
		}
		t = CLAMP (t / MAX (len, 1e-9f), 0.0f, 1.0f);
		for (k = 0; k < 3; k++)
		{
			e[k] = p[k] - a[k] - far[k] * t;
			d += e[k] * e[k];
		}
		d = sqrtf (d);
		if (d >= bone->radius + radius || d < 1e-6f)
			continue;
		for (k = 0; k < 3; k++)
			p[k] += e[k] / d * (bone->radius + radius - d);
	}
}

/*
 * The far end of each joint is a weight on a spring towards where the pose
 * wants it.  It is carried along with the body, and pushed back when the body
 * gets faster: a steady ride is the same as standing still, at any speed and
 * frame rate, and setting off, stopping and turning move it.
 */
static void
update_chains (LrgPersonComponent *self,
               gfloat              delta)
{
	const LrgRigBone *bones;
	LrgBonePose       inverse;
	gfloat            down[3] = { 0.0f, -1.0f, 0.0f }, wind[3], air[3], push[3], step, drag;
	guint             c, i, k, at, steps, s, n;

	if (!self->swing || self->rig->chains->len == 0)
		return;
	bones = _lrg_rig_get_bones (self->rig, &n);
	pose_inverse (&self->root, &inverse);
	quat_rotate (&inverse.rotation_x, down, down);
	quat_rotate (&inverse.rotation_x, self->wind, wind);
	/* whole frames, in steps of at most 1/90 s: a body that has moved on
	 * while the chains have not would make them tremble */
	delta = MIN (delta, 0.1f);
	steps = self->swings_fresh ? (guint) ceilf (delta * 90.0f - 1e-3f) : 0;
	step = steps > 0 ? delta / (gfloat) steps : 0.0f;
	/* the body takes most of the air around it along; a car takes all */
	drag = self->sits ? 0.0f : 0.3f;
	for (k = 0; k < 3; k++)
	{
		air[k] = -self->way[k] * drag;
		push[k] = steps > 0 ? self->swung_way[k] - self->way[k] : 0.0f;
	}
	if (steps > 0 || !self->swings_fresh)
		memcpy (self->swung_way, self->way, sizeof self->way);
	quat_rotate (&inverse.rotation_x, air, air);
	quat_rotate (&inverse.rotation_x, push, push);
	if (self->sits)
		memset (wind, 0, sizeof wind);
	at = 0;
	for (c = 0; c < self->rig->chains->len; c++)
	{
		const LrgRigChain *chain = &g_array_index (self->rig->chains, LrgRigChain, c);

		for (i = 0; i < chain->bones->len; i++, at++)
		{
			const gint        b = g_array_index (chain->bones, gint, i);
			const LrgRigBone *bone = &bones[b];
			Swing            *swing;
			gfloat            rest[3], home[3], p[3], v[3], now[3], length = 0.0f, len, q[4], base[4], cosine, limit;

			if (at >= self->swings->len)
				g_array_set_size (self->swings, at + 1);
			swing = &g_array_index (self->swings, Swing, at);
			/* where the pose has it, on the parent as it swings now */
			_lrg_rig_to_world (self->rig, self->local, self->world, (guint) b);
			for (k = 0; k < 3; k++)
			{
				rest[k] = bone->to[k] - bone->at[k];
				length += rest[k] * rest[k];
			}
			length = sqrtf (length);
			if (length < 1e-5f)
				continue;
			quat_rotate (&self->world[b].rotation_x, rest, rest);
			for (k = 0; k < 3; k++)
				home[k] = (&self->world[b].position_x)[k] + rest[k];
			if (!self->swings_fresh)
			{
				quat_rotate (&self->root.rotation_x, home, swing->at);
				memset (swing->way, 0, sizeof swing->way);
			}
			/* into the space of the body */
			quat_rotate (&inverse.rotation_x, swing->at, p);
			quat_rotate (&inverse.rotation_x, swing->way, v);
			for (k = 0; k < 3; k++)
				v[k] += push[k];
			for (s = 0; s < steps; s++)
			{
				const gfloat gust = 0.6f + 0.4f * sinf (self->time * 5.3f + (gfloat) at * 1.7f) * sinf (self->time * 1.9f + (gfloat) c);

				for (k = 0; k < 3; k++)
				{
					v[k] += (chain->stiffness * (home[k] - p[k]) + chain->gravity * down[k] + wind[k] * gust * WIND_PUSH +
					         chain->damping * air[k]) * step;
					v[k] /= 1.0f + chain->damping * step;
					p[k] += v[k] * step;
				}
				push_out (self, p, chain->radius);
			}
			/* it keeps its length */
			len = 0.0f;
			for (k = 0; k < 3; k++)
			{
				now[k] = p[k] - (&self->world[b].position_x)[k];
				rest[k] /= length;
				len += now[k] * now[k];
			}
			len = sqrtf (len);
			cosine = 0.0f;
			for (k = 0; k < 3; k++)
			{
				now[k] = len > 1e-6f ? now[k] / len : rest[k];
				cosine += now[k] * rest[k];
			}
			limit = chain->limit * (gfloat) G_PI / 180.0f;
			quat_between (rest, now, q);
			if (acosf (CLAMP (cosine, -1.0f, 1.0f)) > limit)
			{
				const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

				quat_mix (none, q, limit / acosf (CLAMP (cosine, -1.0f, 1.0f)), q);
				quat_rotate (q, rest, now);
			}
			for (k = 0; k < 3; k++)
				p[k] = (&self->world[b].position_x)[k] + now[k] * length;
			quat_rotate (&self->root.rotation_x, p, swing->at);
			quat_rotate (&self->root.rotation_x, v, swing->way);
			/* the turn in the space of the parent */
			quat_mul (q, &self->world[b].rotation_x, q);
			if (bone->parent >= 0)
			{
				quat_conjugate (&self->world[bone->parent].rotation_x, base);
				quat_mul (base, q, q);
			}
			memcpy (&self->local[b].rotation_x, q, sizeof q);
			_lrg_rig_to_world (self->rig, self->local, self->world, (guint) b);
		}
	}
	self->swings_fresh = TRUE;
}

/* Layers over the first come in with their states, and leave for the state
 * "none". */
static void
fade_layers (LrgPersonComponent *self,
             gfloat              delta)
{
	guint i;

	for (i = 1; i < lrg_anim_graph_get_layer_count (self->graph); i++)
	{
		LrgAnimationLayer        *layer = lrg_anim_graph_get_layer (self->graph, i);
		LrgAnimationStateMachine *machine = lrg_animation_layer_get_state_machine (layer);
		const gchar              *state = machine != NULL ? lrg_animation_state_machine_get_current_state_name (machine) : NULL;
		const gfloat              want = state == NULL || g_str_equal (state, "none") ? 0.0f : 1.0f;
		const gfloat              now = lrg_animation_layer_get_weight (layer);

		if (now != want)
			lrg_animation_layer_set_weight (layer, now + CLAMP (want - now, -delta / 0.4f, delta / 0.25f));
	}
}

/* ==========================================================================
 * LrgComponent
 * ========================================================================== */

static void
make_palette (LrgPersonComponent *self,
              LrgEntity3D        *entity)
{
	const LrgRigBone *bones;
	LrgBonePose       home, inverse, root;
	guint             i, k, n;

	bones = _lrg_rig_get_bones (self->rig, &n);
	entity_pose (entity, &home);
	pose_inverse (&home, &inverse);
	pose_compose (&inverse, &self->root, &root);
	for (i = 0; i < n; i++)
	{
		LrgBonePose  pose;
		gfloat      *m = self->palette + 16 * (gsize) i;
		gfloat       rest[3];

		pose_compose (&root, &self->world[i], &pose);
		lrg_bone_pose_to_matrix (&pose, m);
		for (k = 0; k < 3; k++)
			rest[k] = bones[i].at[k];
		for (k = 0; k < 3; k++)
			m[12 + k] -= m[k] * rest[0] + m[4 + k] * rest[1] + m[8 + k] * rest[2];
	}
	lrg_skinned_model_component_set_palette (self->model, self->palette, n);
}

/* How large an entity makes what is on it, by its x; 1 within a thousandth. */
static gfloat
scale_of (LrgEntity3D *entity)
{
	const gfloat *m = entity != NULL ? lrg_entity3d_peek_world_matrix (entity) : NULL;
	const gfloat  s = m != NULL ? sqrtf (m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) : 1.0f;

	return fabsf (s - 1.0f) < 1e-3f ? 1.0f : s;
}

/* How a hand is turned whose palm looks along @toward: its fingers go on past the place,
 * away from the shoulder the arm is at. */
static void
turn_palm (const LrgRigBone *hand,
           const gfloat     *shoulder,
           const gfloat     *at,
           const gfloat     *toward,
           gfloat           *q)
{
	gfloat rest[3];
	gfloat want[3];
	gfloat palm[3] = { 0.0f, 0.0f, hand->at[2] < 0.0f ? 1.0f : -1.0f };     /* to the thigh */
	gfloat r[4];
	gfloat d = 0.0f;
	gfloat a = 0.0f;
	gfloat b = 0.0f;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		rest[k] = hand->to[k] - hand->at[k];
		want[k] = at[k] - shoulder[k];
		d += want[k] * toward[k];
	}
	for (k = 0; k < 3; k++)
	{
		want[k] -= d * toward[k];
		a += want[k] * want[k];
		b += rest[k] * rest[k];
	}
	/* straight ahead of the shoulder: fingers up */
	if (a < 1e-6f)
	{
		want[0] = want[2] = 0.0f;
		want[1] = a = 1.0f;
	}
	for (k = 0; k < 3; k++)
	{
		want[k] /= sqrtf (a);
		rest[k] /= sqrtf (MAX (b, 1e-12f));
	}
	quat_between (rest, want, q);
	quat_rotate (q, palm, palm);
	/* about the fingers until it looks there */
	a = palm[0] * toward[0] + palm[1] * toward[1] + palm[2] * toward[2];
	b = (palm[1] * toward[2] - palm[2] * toward[1]) * want[0] + (palm[2] * toward[0] - palm[0] * toward[2]) * want[1]
	    + (palm[0] * toward[1] - palm[1] * toward[0]) * want[2];
	a = 0.5f * atan2f (b, a);
	for (k = 0; k < 3; k++)
		r[k] = want[k] * sinf (a);
	r[3] = cosf (a);
	quat_mul (r, q, q);
}

/* The hands that were sent somewhere, or come back from there. */
static void
update_reaches (LrgPersonComponent *self,
                gfloat              delta)
{
	const LrgRigBone *bones;
	LrgBonePose       inverse;
	guint             n;
	guint             i;
	guint             k;

	if (self->reaches == NULL || self->reaches->len == 0)
		return;
	bones = _lrg_rig_get_bones (self->rig, &n);
	pose_inverse (&self->root, &inverse);
	for (i = self->reaches->len; i-- > 0;)
	{
		Reach            *reach = &g_array_index (self->reaches, Reach, i);
		const LrgRigLimb *limb;
		gint              end;
		gfloat            palm[3];
		gfloat            at[3];

		reach->weight = CLAMP (reach->weight + (reach->wanted ? delta : -delta) / MAX (reach->seconds, 1e-3f), 0.0f, 1.0f);
		if (reach->weight <= 0.0f && !reach->wanted)
		{
			g_array_remove_index_fast (self->reaches, i);
			continue;
		}
		if (reach->limb >= self->rig->limbs->len)
			continue;
		limb = &g_array_index (self->rig->limbs, LrgRigLimb, reach->limb);
		end = limb->bones[2];
		if (reach->toward[0] != 0.0f || reach->toward[1] != 0.0f || reach->toward[2] != 0.0f)
		{
			gfloat toward[3];
			gfloat q[4];

			quat_rotate (&inverse.rotation_x, reach->toward, toward);
			quat_rotate (&inverse.rotation_x, reach->at, at);
			at[0] += inverse.position_x;
			at[1] += inverse.position_y;
			at[2] += inverse.position_z;
			turn_palm (&bones[end], &self->world[limb->bones[0]].position_x, at, toward, q);
			for (k = 0; k < 3; k++)
				palm[k] = bones[end].to[k] - bones[end].at[k];
			quat_rotate (q, palm, palm);
			for (k = 0; k < 3; k++)
				at[k] -= palm[k];
			_lrg_rig_reach (self->rig, reach->limb, at, NULL, q, ease (reach->weight), self->local, self->world);
			continue;
		}
		{
			/* the wrist stays as straight as the animation has it, and the middle of the palm
			 * gets there: where that is hangs on how the arm lies then, so twice */
			const LrgBonePose was = self->local[end];
			guint             turn;

			for (turn = 0; turn < 2; turn++)
			{
				for (k = 0; k < 3; k++)
					palm[k] = bones[end].to[k] - bones[end].at[k];
				quat_rotate (&self->world[end].rotation_x, palm, palm);
				quat_rotate (&inverse.rotation_x, reach->at, at);
				at[0] += inverse.position_x - palm[0];
				at[1] += inverse.position_y - palm[1];
				at[2] += inverse.position_z - palm[2];
				_lrg_rig_reach (self->rig, reach->limb, at, NULL, NULL, ease (reach->weight), self->local, self->world);
				memcpy (&self->local[end].rotation_x, &was.rotation_x, 4 * sizeof (gfloat));
				_lrg_rig_to_world (self->rig, self->local, self->world, (guint) end);
			}
		}
	}
}

static void
stand_up (LrgPersonComponent *self)
{
	g_clear_pointer (&self->limp, _lrg_person_limp_free);
	if (self->upright != NULL && lrg_component_get_entity (self->upright) == lrg_component_get_entity (LRG_COMPONENT (self)))
		lrg_component_set_enabled (self->upright, TRUE);
	g_clear_object (&self->upright);
}

/* Physics has the body as far as strength does not hold it. */
static void
update_limp (LrgPersonComponent *self,
             LrgEntity3D        *entity)
{
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld  *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;

	if (self->strength >= 1.0f || physics == NULL)
	{
		if (self->limp != NULL || self->upright != NULL)
			stand_up (self);
		return;
	}
	if (self->limp == NULL)
	{
		g_autoptr(GError) error = NULL;
		LrgComponent     *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (self->limp_failed)
			return;
		if (scale_of (entity) != 1.0f)
		{
			/* bodies of physics have no scale: a rig of that size has */
			self->limp_failed = TRUE;
			g_warning ("person3d: nobody falls who is made larger or smaller by their entity; use a rig of that size");
			return;
		}
		self->limp = _lrg_person_limp_new (self->rig, self->body_mass, self->local, &self->root, self->way, physics, &error);
		if (self->limp == NULL)
		{
			self->limp_failed = TRUE;
			g_warning ("person3d: nobody falls: %s", error->message);
			return;
		}
		/* the body it walked about in would lie in the middle of it */
		if (body != NULL && lrg_component_get_enabled (body))
		{
			/* one may be held still, by somebody who became another person as they lay */
			g_set_object (&self->upright, body);
			lrg_component_set_enabled (body, FALSE);
		}
	}
	else
		self->root = *_lrg_person_limp_get_root (self->limp);
	_lrg_person_limp_drive (self->limp, self->local, self->strength);
	_lrg_person_limp_read (self->limp, self->local);
}

static void
lrg_person_component_update (LrgComponent *component,
                             gfloat        delta)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	gfloat              moved[3], yaw;
	gboolean            first;

	if (entity == NULL || !ensure_body (self, self->wait) || self->model == NULL)
		return;
	if (!isfinite (delta) || delta < 0.0f)
		delta = 0.0f;
	delta = MIN (delta, 0.25f);
	self->time = fmodf (self->time + delta, 3600.0f);
	first = !self->has_last;
	update_root (self, entity, delta);
	if (self->poser != NULL)
	{
		_lrg_rig_rest (self->rig, self->local);
		self->poser (self, self->rig, &self->root, scale_of (entity), delta, self->local, self->poser_data);
	}
	else if (self->graph != NULL)
	{
		if (first && self->sits && self->has_seated)
		{
			/* it was made sitting: the way there is behind it */
			guint i;

			lrg_anim_graph_set_bool (self->graph, "seated", TRUE);
			for (i = 0; i < 100; i++)
				lrg_anim_graph_update (self->graph, 0.1f);
		}
		if (self->has_speed)
			lrg_anim_graph_set_float (self->graph, "speed", self->speed * (1.0f - self->swim_share));
		if (self->has_turn)
			lrg_anim_graph_set_float (self->graph, "turn", self->turning);
		if (self->has_seated)
			lrg_anim_graph_set_bool (self->graph, "seated", self->sits);
		if (self->has_speaking)
			lrg_anim_graph_set_bool (self->graph, "speaking", self->words->len > 0);
		lrg_anim_graph_update (self->graph, delta);
		fade_layers (self, delta);
		lrg_anim_graph_evaluate (self->graph, self->skeleton, self->local, self->n_bones, moved, &yaw);
	}
	else
		_lrg_rig_rest (self->rig, self->local);
	if (self->pushes != NULL && self->pushes->len > 0)
		update_pushes (self, delta);
	_lrg_rig_to_world (self->rig, self->local, self->world, 0);
	update_gaze (self, delta);
	update_mouth (self, delta);
	update_face (self, delta);
	_lrg_rig_to_world (self->rig, self->local, self->world, 0);
	update_thrown (self, delta);
	update_hands (self);
	update_driver (self, delta);
	update_levers (self);
	update_swim (self, delta);
	if (self->feet != NULL && self->swim_share <= 0.0f)
		self->feet (self, self->rig, &self->root, scale_of (entity), delta, self->local, self->world, self->feet_data);
	if (self->arms != NULL && self->swim_share <= 0.0f)
		self->arms (self, self->rig, &self->root, scale_of (entity), delta, self->local, self->world, self->arms_data);
	update_reaches (self, delta);
	if (self->taken != NULL)
	{
		if (self->limp != NULL || self->upright != NULL)
			stand_up (self);
		self->taken (self, self->local, &self->root, delta, self->taken_data);
	}
	/* somebody who became another person as they lay there has no limp body any more, and
	 * the one they stand in is off still */
	else if (self->strength < 1.0f || self->limp != NULL || self->upright != NULL)
		update_limp (self, entity);
	_lrg_rig_twist (self->rig, self->local);
	_lrg_rig_to_world (self->rig, self->local, self->world, 0);
	update_chains (self, delta);
	make_palette (self, entity);
	_lrg_person_hair_rise (self->hair, delta);
	_lrg_person_hair_set_bare (&self->hair, self->bareheaded, self->flat_time);
	_lrg_person_hair_follow (&self->hair, entity, self->person, self->palette, self->n_bones,
	                         self->bone[BONE_HEAD] >= 0 ? self->palette + 16 * (gsize) self->bone[BONE_HEAD] : NULL, self->wind);
	if (self->skin != NULL)
		self->skin->moved (self, delta, self->skin_data);
}

/* The cards of hair that swings are left out, those of others are there. */
static void
show_cards (LrgPersonComponent *self)
{
	guint i;

	for (i = 0; (self->hair != NULL || self->taken_off != 0) && self->level >= 0 && i < self->parts[self->level]->len; i++)
	{
		const guint    part = g_array_index (self->parts[self->level], guint, i);
		LrgMaterial   *is = lrg_skinned_model_component_get_submesh_material (self->model, i);
		LrgMaterial   *nothing = _lrg_person_hair_get_nothing ();
		const gboolean gone = part < 64 && (self->taken_off >> part & 1u) != 0;

		if (gone || _lrg_person_hair_covers (self->hair, part))
		{
			if (is != nothing)
				lrg_skinned_model_component_set_submesh_material (self->model, i, nothing);
		}
		else if (is == nothing)
			lrg_skinned_model_component_set_submesh_material (self->model, i, part_material (self, part));
	}
}

void
_lrg_person_component_set_poser (LrgPersonComponent *self,
                                 LrgPersonPoser      poser,
                                 gpointer            user_data)
{
	g_return_if_fail (LRG_IS_PERSON_COMPONENT (self));

	self->poser = poser;
	self->poser_data = poser != NULL ? user_data : NULL;
}

/* Comes before the model component beside it, which draws. */
static void
lrg_person_component_collect_render (LrgComponent  *component,
                                     LrgRenderList *list)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (component);
	gfloat              eye[3], d = 0.0f;
	guint               level, k;

	/* a world nobody runs, as in an editor, shows people at rest */
	if (!self->has_last && lrg_component_get_entity (component) != NULL && ensure_body (self, FALSE))
		lrg_person_component_update (component, 0.0f);
	if (self->person == NULL || self->model == NULL || !self->has_last)
		return;
	lrg_render_list_get_eye (list, eye);
	for (k = 0; k < 3; k++)
		d += (eye[k] - (&self->root.position_x)[k]) * (eye[k] - (&self->root.position_x)[k]);
	d = sqrtf (d);
	/* not back and forth at the border */
	if (self->level >= 0)
		d *= self->level == 0 ? 0.95f : 1.05f;
	level = d > self->far_distance ? 2 : d > self->middle_distance ? 1 : 0;
	/* strands in the finest level, cards further away */
	_lrg_person_hair_show (self->hair, level == 0);
	if (ensure_level (self, level))
	{
		show_level (self, level);
		show_cards (self);
		if (self->skin != NULL)
			self->skin->shown (self, lrg_model_animator_get_model (self->levels[level]), level, d, self->skin_data);
	}
}

static void
lrg_person_component_attached_entity (LrgComponent *component,
                                      LrgEntity3D  *entity)
{
	(void) entity;
	begin_body (LRG_PERSON_COMPONENT (component));
}

/* What fell is of the physics of the world it fell in. */
static void
lrg_person_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	stand_up (LRG_PERSON_COMPONENT (component));
}

static void
lrg_person_component_detached_entity (LrgComponent *component,
                                      LrgEntity3D  *entity)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (component);

	if (self->belted_in != NULL)
		_lrg_motor_vehicle_component_seat (self->belted_in, self->belted_on, NULL);
	g_clear_weak_pointer (&self->belted_in);
	if (self->model != NULL)
	{
		LrgSkinnedModelComponent *model = self->model;

		g_object_remove_weak_pointer (G_OBJECT (model), (gpointer *) &self->model);
		self->model = NULL;
		lrg_entity3d_remove_component (entity, LRG_COMPONENT (model));
	}
	drop_body (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_person_component_dispose (GObject *object)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (object);

	if (self->model != NULL)
	{
		g_object_remove_weak_pointer (G_OBJECT (self->model), (gpointer *) &self->model);
		self->model = NULL;
	}
	drop_body (self);
	g_clear_weak_pointer (&self->belted_in);
	g_clear_object (&self->upright);

	G_OBJECT_CLASS (lrg_person_component_parent_class)->dispose (object);
}

static void
lrg_person_component_finalize (GObject *object)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (object);

	g_free (self->file);
	g_free (self->seat);
	g_free (self->wheel);
	g_free (self->drives);
	g_free (self->wears);
	g_free (self->look_at);
	g_array_unref (self->words);
	g_array_unref (self->swings);
	g_rand_free (self->random);

	G_OBJECT_CLASS (lrg_person_component_parent_class)->finalize (object);
}

static void
lrg_person_component_get_property (GObject    *object,
                                   guint       id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (object);

	switch (id)
	{
	case PROP_PERSON_PATH:            g_value_set_string (value, self->file); break;
	case PROP_SEAT:              g_value_set_string (value, self->seat); break;
	case PROP_WHEEL:             g_value_set_string (value, self->wheel); break;
	case PROP_DRIVES:            g_value_set_string (value, self->drives); break;
	case PROP_WHEEL_RADIUS:      g_value_set_float (value, self->wheel_radius); break;
	case PROP_STEERING:          g_value_set_float (value, self->steering); break;
	case PROP_SEAT_TIME:         g_value_set_float (value, self->seat_time); break;
	case PROP_LOOK_AT:           g_value_set_string (value, self->look_at); break;
	case PROP_LOOK_HEIGHT:       g_value_set_float (value, self->look_height); break;
	case PROP_LOOK_WEIGHT:       g_value_set_float (value, self->look_weight); break;
	case PROP_EXPRESSION:        g_value_set_enum (value, (gint) self->expression); break;
	case PROP_EXPRESSION_WEIGHT: g_value_set_float (value, self->expression_weight); break;
	case PROP_SWING:             g_value_set_boolean (value, self->swing); break;
	case PROP_WIND:              g_value_take_string (value, _lrg_groom_numbers_to_text (self->wind, 3)); break;
	case PROP_MIDDLE_DISTANCE:   g_value_set_float (value, self->middle_distance); break;
	case PROP_FAR_DISTANCE:      g_value_set_float (value, self->far_distance); break;
	case PROP_LID_ANGLE:         g_value_set_float (value, self->lid_closed); break;
	case PROP_JAW_ANGLE:         g_value_set_float (value, self->jaw_open); break;
	case PROP_JAW_REST:          g_value_set_float (value, self->jaw_rest); break;
	case PROP_WAIT:              g_value_set_boolean (value, self->wait); break;
	case PROP_STRENGTH:          g_value_set_float (value, self->strength); break;
	case PROP_BODY_MASS:         g_value_set_float (value, self->body_mass); break;
	case PROP_BELLY:             g_value_set_float (value, self->belly); break;
	case PROP_HIPS:              g_value_set_float (value, self->hips); break;
	case PROP_SHOULDERS:         g_value_set_float (value, self->shoulders); break;
	case PROP_MUSCLE:            g_value_set_float (value, self->muscle); break;
	default:                     G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_person_component_set_property (GObject      *object,
                                   guint         id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgPersonComponent *self = LRG_PERSON_COMPONENT (object);

	switch (id)
	{
	case PROP_PERSON_PATH:
		if (!g_set_str (&self->file, g_value_get_string (value)))
			return;
		drop_body (self);
		if (lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
			begin_body (self);
		break;
	case PROP_SEAT:              g_set_str (&self->seat, g_value_get_string (value)); break;
	case PROP_WHEEL:             g_set_str (&self->wheel, g_value_get_string (value)); break;
	case PROP_DRIVES:            g_set_str (&self->drives, g_value_get_string (value)); break;
	case PROP_WHEEL_RADIUS:      self->wheel_radius = g_value_get_float (value); break;
	case PROP_STEERING:          self->steering = g_value_get_float (value); break;
	case PROP_SEAT_TIME:         self->seat_time = g_value_get_float (value); break;
	case PROP_LOOK_AT:           g_set_str (&self->look_at, g_value_get_string (value)); break;
	case PROP_LOOK_HEIGHT:       self->look_height = g_value_get_float (value); break;
	case PROP_LOOK_WEIGHT:       self->look_weight = g_value_get_float (value); break;
	case PROP_EXPRESSION:        self->expression = (LrgPersonExpression) g_value_get_enum (value); break;
	case PROP_EXPRESSION_WEIGHT: self->expression_weight = g_value_get_float (value); break;
	case PROP_SWING:
		self->swing = g_value_get_boolean (value);
		self->swings_fresh = FALSE;
		break;
	case PROP_WIND:
	{
		g_autoptr(GArray) numbers = g_array_new (FALSE, TRUE, sizeof (gfloat));

		if (g_value_get_string (value) != NULL &&
		    (!_lrg_groom_numbers_from_text (g_value_get_string (value), numbers) || numbers->len != 3))
		{
			g_warning ("person3d: wind is three numbers, \"x y z\", not \"%s\"", g_value_get_string (value));
			return;
		}
		g_array_set_size (numbers, 3);
		memcpy (self->wind, numbers->data, sizeof self->wind);
		break;
	}
	case PROP_MIDDLE_DISTANCE:   self->middle_distance = g_value_get_float (value); break;
	case PROP_FAR_DISTANCE:      self->far_distance = g_value_get_float (value); break;
	case PROP_LID_ANGLE:         self->lid_closed = g_value_get_float (value); break;
	case PROP_JAW_ANGLE:         self->jaw_open = g_value_get_float (value); break;
	case PROP_JAW_REST:          self->jaw_rest = g_value_get_float (value); break;
	case PROP_WAIT:              self->wait = g_value_get_boolean (value); break;
	case PROP_STRENGTH:          self->strength = g_value_get_float (value); break;
	case PROP_BODY_MASS:         self->body_mass = g_value_get_float (value); break;
	case PROP_BELLY:             self->belly = g_value_get_float (value); break;
	case PROP_HIPS:              self->hips = g_value_get_float (value); break;
	case PROP_SHOULDERS:         self->shoulders = g_value_get_float (value); break;
	case PROP_MUSCLE:            self->muscle = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_person_component_class_init (LrgPersonComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	/* hair lies on people */
	_lrg_person_near_tell ();

	object_class->dispose = lrg_person_component_dispose;
	object_class->finalize = lrg_person_component_finalize;
	object_class->get_property = lrg_person_component_get_property;
	object_class->set_property = lrg_person_component_set_property;

	component_class->attached_entity = lrg_person_component_attached_entity;
	component_class->detached_entity = lrg_person_component_detached_entity;
	component_class->world_exited = lrg_person_component_world_exited;
	component_class->update = lrg_person_component_update;
	component_class->collect_render = lrg_person_component_collect_render;

	/**
	 * LrgPersonComponent:person-path:
	 *
	 * The `.person.yaml` file.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PERSON_PATH] = g_param_spec_string ("person-path", NULL, "Person file", NULL, rw);

	/**
	 * LrgPersonComponent:seat:
	 *
	 * The entity to sit on, or %NULL to stand: a name, or names from the
	 * outside in with slashes (`Car/Seat`).  The hips go to its origin, and
	 * the body looks along its x axis.  The way there and back takes
	 * #LrgPersonComponent:seat-time.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEAT] = g_param_spec_string ("seat", NULL, "Entity to sit on", NULL, rw);

	/**
	 * LrgPersonComponent:wheel:
	 *
	 * The steering wheel to hold while sitting, named as the seat is.  Its y
	 * axis is the column and points to the driver.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WHEEL] = g_param_spec_string ("wheel", NULL, "Steering wheel to hold", NULL, rw);

	/**
	 * LrgPersonComponent:drives:
	 *
	 * The entity of a `motor-vehicle3d` to drive, named as the seat is.  Without
	 * another #LrgPersonComponent:seat the body sits at its entity `driver`, and
	 * without another #LrgPersonComponent:wheel it holds its `steering-wheel`.
	 * Hands and feet do what the vehicle is told: they turn the wheel, press
	 * `pedal-throttle`, `pedal-brake` and `pedal-clutch`, and go to `gear-lever`
	 * to shift by hand.  #LrgPersonComponent:steering is not used then.  Whoever
	 * drives it sets the properties of the vehicle; the person only shows it.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DRIVES] = g_param_spec_string ("drives", NULL, "Entity with the vehicle to drive", NULL, rw);

	/**
	 * LrgPersonComponent:wheel-radius:
	 *
	 * From the middle of the wheel to its rim.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WHEEL_RADIUS] = g_param_spec_float ("wheel-radius", NULL, "Radius of the wheel", 0.01f, 10.0f, 0.18f, rw);

	/**
	 * LrgPersonComponent:steering:
	 *
	 * Degrees the wheel is turned, to the right when positive.  The entity
	 * of the wheel turns about its y axis, and the hands go with it.
	 *
	 * Since: 0.34
	 */
	properties[PROP_STEERING] = g_param_spec_float ("steering", NULL, "Turn of the wheel in degrees", -1080.0f, 1080.0f,
	                                                0.0f, rw);

	/**
	 * LrgPersonComponent:seat-time:
	 *
	 * Seconds it takes to sit down or to get up.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEAT_TIME] = g_param_spec_float ("seat-time", NULL, "Seconds to sit down", 0.0f, 60.0f, 1.6f, rw);

	/**
	 * LrgPersonComponent:look-at:
	 *
	 * The entity eyes and head turn to; the face of another person.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LOOK_AT] = g_param_spec_string ("look-at", NULL, "Entity to look at", NULL, rw);

	/**
	 * LrgPersonComponent:look-height:
	 *
	 * How far above its origin to look at an entity that is no person.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LOOK_HEIGHT] = g_param_spec_float ("look-height", NULL, "Height to look at", -1e3f, 1e3f, 0.0f, rw);

	/**
	 * LrgPersonComponent:look-weight:
	 *
	 * How much of the way to the thing head and eyes go.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LOOK_WEIGHT] = g_param_spec_float ("look-weight", NULL, "Attention", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:expression:
	 *
	 * What the face says.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EXPRESSION] = g_param_spec_enum ("expression", NULL, "Expression", LRG_TYPE_PERSON_EXPRESSION,
	                                                 LRG_PERSON_EXPRESSION_NEUTRAL, rw);

	/**
	 * LrgPersonComponent:expression-weight:
	 *
	 * How clearly.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EXPRESSION_WEIGHT] = g_param_spec_float ("expression-weight", NULL, "Strength of the expression",
	                                                         0.0f, 2.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:swing:
	 *
	 * Whether the chains of the rig (hems, scarves) move by themselves.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SWING] = g_param_spec_boolean ("swing", NULL, "Chains swing", TRUE, rw);

	/**
	 * LrgPersonComponent:wind:
	 *
	 * The velocity of the wind on the chains in the world as "x y z", in units
	 * (metres) a second as for #LrgLandscapeComponent:wind and
	 * lrg_cloth_set_wind(); some 9 is a fresh breeze.  %NULL for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND] = g_param_spec_string ("wind", NULL, "Wind on the chains in units a second (x y z)", "0 0 0", rw);

	/**
	 * LrgPersonComponent:middle-distance:
	 *
	 * From here on the second level of detail is drawn.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MIDDLE_DISTANCE] = g_param_spec_float ("middle-distance", NULL, "Distance of the second level",
	                                                       0.0f, 1e6f, 9.0f, rw);

	/**
	 * LrgPersonComponent:far-distance:
	 *
	 * From here on the coarsest level is drawn.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FAR_DISTANCE] = g_param_spec_float ("far-distance", NULL, "Distance of the last level",
	                                                    0.0f, 1e6f, 28.0f, rw);

	/**
	 * LrgPersonComponent:lid-angle:
	 *
	 * Degrees the upper lids turn about the eyes to close them.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LID_ANGLE] = g_param_spec_float ("lid-angle", NULL, "Degrees to close the lids", 0.0f, 90.0f, 34.0f, rw);

	/**
	 * LrgPersonComponent:jaw-angle:
	 *
	 * Degrees the jaw opens for the widest vowel.
	 *
	 * Since: 0.34
	 */
	properties[PROP_JAW_ANGLE] = g_param_spec_float ("jaw-angle", NULL, "Degrees the jaw opens", 0.0f, 45.0f, 9.0f, rw);

	/**
	 * LrgPersonComponent:jaw-rest:
	 *
	 * Degrees the jaw is closed further than in the mesh, whose lips are
	 * modelled apart.
	 *
	 * Since: 0.34
	 */
	properties[PROP_JAW_REST] = g_param_spec_float ("jaw-rest", NULL, "Degrees to close the modelled mouth", -20.0f, 20.0f,
	                                                0.0f, rw);

	/**
	 * LrgPersonComponent:wait:
	 *
	 * Making a body takes seconds.  It happens in the background from the
	 * moment the component is on an entity; with %TRUE the first update waits
	 * for the end of it, as part of loading a level.  With %FALSE the game
	 * goes on and the person appears when it is ready: for somebody who comes
	 * later.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WAIT] = g_param_spec_boolean ("wait", NULL, "First update waits for the body", TRUE, rw);

	/**
	 * LrgPersonComponent:strength:
	 *
	 * How much of their strength somebody has.  With 1 the animation has the body.  With
	 * less the physics of the level has it, by an #LrgRagdoll with the weight of a person's
	 * parts: muscles pull towards what the animation wants, as strongly as this says, and
	 * knees and hips give way, all of it from a half on.  With 0 nobody holds anything.
	 * Let it fall over some seconds for somebody who sinks down.  Back at 1 the animation
	 * has the body again, at once and where the entity is: how somebody gets up is the
	 * game's.
	 *
	 * Since: 0.38
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Of a person who stands; less, and the body sinks down", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:body-mass:
	 *
	 * Kilograms, for when the body is physics' (#LrgPersonComponent:strength).
	 *
	 * Since: 0.38
	 */
	properties[PROP_BODY_MASS] = g_param_spec_float ("body-mass", NULL, "Kilograms, when it falls", 1.0f, 1000.0f, 75.0f, rw);

	/**
	 * LrgPersonComponent:belly:
	 *
	 * How much of what they weigh more or less than a mean body of their height (24.2 kg/m2)
	 * sits in the trunk, times what it is in people.  #LrgLivingComponent goes by this and the
	 * next three (#LrgBodyBuild); how they are drawn does not change.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BELLY] = g_param_spec_float ("belly", NULL, "Times what sits in the trunk of who is heavy or thin", 0.0f, 100.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:hips:
	 *
	 * The same for thighs and shanks.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HIPS] = g_param_spec_float ("hips", NULL, "Times what sits at the legs of who is heavy or thin", 0.0f, 100.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:shoulders:
	 *
	 * The same for arms, head and the chest.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SHOULDERS] = g_param_spec_float ("shoulders", NULL, "Times what sits at arms and chest of who is heavy or thin", 0.0f, 100.0f, 1.0f, rw);

	/**
	 * LrgPersonComponent:muscle:
	 *
	 * How much of what they weigh more is muscle: 0 as much as in people of that weight, 1
	 * all of it.  They are stronger by it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_MUSCLE] = g_param_spec_float ("muscle", NULL, "How much of what they weigh more is muscle", 0.0f, 1.0f, 0.0f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_person_component_init (LrgPersonComponent *self)
{
	self->level = -1;
	self->wheel_radius = 0.18f;
	self->seat_time = 1.6f;
	self->look_weight = 1.0f;
	self->expression_weight = 1.0f;
	self->swing = TRUE;
	self->wait = TRUE;
	self->strength = 1.0f;
	self->body_mass = 75.0f;
	self->belly = self->hips = self->shoulders = 1.0f;
	self->middle_distance = 9.0f;
	self->far_distance = 28.0f;
	self->lid_closed = 34.0f;
	self->jaw_open = 9.0f;
	self->blink = 1.0f;
	self->blink_left = 1.5f;
	self->words = g_array_new (FALSE, FALSE, sizeof (Mouth));
	self->swings = g_array_new (FALSE, TRUE, sizeof (Swing));
	/* the same every time the program runs, different for each */
	{
		static gint count = 0;

		self->random = g_rand_new_with_seed (1234u + 77u * (guint32) g_atomic_int_add (&count, 1));
	}
	lrg_bone_pose_set_identity (&self->root);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgPersonComponent *
lrg_person_component_new (const gchar *path)
{
	return (LrgPersonComponent *) g_object_new (LRG_TYPE_PERSON_COMPONENT, "person-path", path, NULL);
}

LrgPerson *
lrg_person_component_get_person (LrgPersonComponent *self)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), NULL);
	return self->person;
}

LrgAnimGraph *
lrg_person_component_get_graph (LrgPersonComponent *self)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), NULL);
	return self->graph;
}

gboolean
lrg_person_component_perform (LrgPersonComponent *self,
                              const gchar        *action)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), FALSE);
	g_return_val_if_fail (action != NULL, FALSE);

	if (self->graph == NULL || !graph_has (self->graph, action, LRG_ANIM_PARAMETER_TRIGGER))
		return FALSE;
	lrg_anim_graph_set_trigger (self->graph, action);
	return TRUE;
}

void
lrg_person_component_speak (LrgPersonComponent *self,
                            const gchar        *text,
                            gfloat              seconds)
{
	const gchar *p;

	g_return_if_fail (LRG_IS_PERSON_COMPONENT (self));
	g_return_if_fail (isfinite (seconds));

	g_array_set_size (self->words, 0);
	self->speech_time = 0.0f;
	self->speech_length = seconds;
	if (text == NULL || !(seconds > 0.0f) || !g_utf8_validate (text, -1, NULL))
		return;
	for (p = text; *p != '\0'; p = g_utf8_next_char (p))
	{
		const gunichar c = g_utf8_get_char (p);
		Mouth          mouth = { 0 };

		if (mouth_of (c, &mouth))
			g_array_append_val (self->words, mouth);
		else if (g_unichar_isalpha (c))
		{
			/* other scripts: something between open and closed */
			mouth.open = 0.25f + 0.35f * (gfloat) (c % 3) / 2.0f;
			mouth.wide = 0.2f * (gfloat) (c % 2);
			g_array_append_val (self->words, mouth);
		}
		else if (g_unichar_ispunct (c) && c != '\'')
		{
			/* a breath */
			g_array_append_val (self->words, mouth);
			g_array_append_val (self->words, mouth);
			g_array_append_val (self->words, mouth);
		}
		else if (self->words->len > 0)
		{
			/* between words the mouth only half closes */
			mouth = g_array_index (self->words, Mouth, self->words->len - 1);
			mouth.open *= 0.4f;
			mouth.press = 0.0f;
			g_array_append_val (self->words, mouth);
		}
	}
}

gboolean
lrg_person_component_is_speaking (LrgPersonComponent *self)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), FALSE);
	return self->words->len > 0;
}

gboolean
lrg_person_component_is_seated (LrgPersonComponent *self)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), FALSE);
	return self->sits && self->seated >= 1.0f;
}

gboolean
lrg_person_component_get_bone_position (LrgPersonComponent *self,
                                        const gchar        *bone,
                                        gfloat             *out_position)
{
	LrgBonePose pose;
	gint        b;

	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), FALSE);
	g_return_val_if_fail (bone != NULL, FALSE);
	g_return_val_if_fail (out_position != NULL, FALSE);

	b = self->rig != NULL && self->has_last ? lrg_rig_find_bone (self->rig, bone) : -1;
	if (b < 0)
		return FALSE;
	pose_compose (&self->root, &self->world[b], &pose);
	memcpy (out_position, &pose.position_x, 3 * sizeof (gfloat));
	if (scale_of (lrg_component_get_entity (LRG_COMPONENT (self))) != 1.0f)
	{
		/* where it is drawn: a body is as large as its entity */
		const gfloat *m = lrg_entity3d_peek_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)));
		LrgBonePose   home, back;
		guint         k;

		entity_pose (lrg_component_get_entity (LRG_COMPONENT (self)), &home);
		pose_inverse (&home, &back);
		pose_compose (&back, &pose, &pose);
		for (k = 0; k < 3; k++)
			out_position[k] = m[k] * pose.position_x + m[4 + k] * pose.position_y + m[8 + k] * pose.position_z + m[12 + k];
	}
	return TRUE;
}

gboolean
lrg_person_component_reach (LrgPersonComponent *self,
                            const gchar        *limb,
                            const gfloat       *position,
                            gfloat              seconds)
{
	gint  which;
	guint i;

	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), FALSE);
	g_return_val_if_fail (limb != NULL, FALSE);

	which = self->rig != NULL ? _lrg_rig_find_limb (self->rig, limb) : -1;
	if (which < 0 || !isfinite (seconds) || (position != NULL && !isfinite (position[0] + position[1] + position[2])))
		return FALSE;
	if (self->reaches == NULL)
		self->reaches = g_array_new (FALSE, TRUE, sizeof (Reach));
	for (i = 0; i < self->reaches->len && g_array_index (self->reaches, Reach, i).limb != (guint) which; i++)
		;
	if (i == self->reaches->len)
	{
		if (position == NULL)
			return TRUE;
		g_array_set_size (self->reaches, i + 1);
		g_array_index (self->reaches, Reach, i).limb = (guint) which;
	}
	{
		Reach *reach = &g_array_index (self->reaches, Reach, i);

		reach->wanted = position != NULL;
		reach->seconds = MAX (seconds, 0.0f);
		if (position != NULL)
			memcpy (reach->at, position, sizeof reach->at);
		/* on its way back it keeps how it was turned */
		if (position != NULL)
			memset (reach->toward, 0, sizeof reach->toward);
	}
	return TRUE;
}

gboolean
lrg_person_component_lay_hand (LrgPersonComponent *self,
                               const gchar        *limb,
                               const gfloat       *position,
                               const gfloat       *toward,
                               gfloat              seconds)
{
	gfloat length;
	gint   which;
	guint  i;
	guint  k;

	g_return_val_if_fail (position != NULL && toward != NULL, FALSE);
	length = sqrtf (toward[0] * toward[0] + toward[1] * toward[1] + toward[2] * toward[2]);
	if (!lrg_person_component_reach (self, limb, position, seconds))
		return FALSE;
	which = _lrg_rig_find_limb (self->rig, limb);
	for (i = 0; i < self->reaches->len; i++)
	{
		Reach *reach = &g_array_index (self->reaches, Reach, i);

		for (k = 0; k < 3 && reach->limb == (guint) which && isfinite (length) && length > 1e-6f; k++)
			reach->toward[k] = toward[k] / length;
	}
	return TRUE;
}

LrgRagdoll *
lrg_person_component_get_ragdoll (LrgPersonComponent *self)
{
	g_return_val_if_fail (LRG_IS_PERSON_COMPONENT (self), NULL);
	return self->limp != NULL ? _lrg_person_limp_get_ragdoll (self->limp) : NULL;
}

static void
unref_if (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

const gfloat *
_lrg_person_component_get_palette (LrgPersonComponent *self,
                                   guint              *out_n_bones)
{
	*out_n_bones = self->has_last ? self->n_bones : 0;
	return self->has_last ? self->palette : NULL;
}

void
_lrg_person_component_set_part_material (LrgPersonComponent *self,
                                         guint               part,
                                         LrgMaterial        *material)
{
	if (self->own_materials == NULL)
		self->own_materials = g_ptr_array_new_with_free_func (unref_if);
	while (self->own_materials->len <= part)
		g_ptr_array_add (self->own_materials, NULL);
	if (g_ptr_array_index (self->own_materials, part) == material)
		return;
	if (g_ptr_array_index (self->own_materials, part) != NULL)
		g_object_unref (g_ptr_array_index (self->own_materials, part));
	self->own_materials->pdata[part] = material != NULL ? g_object_ref (material) : NULL;
	/* it is shown again with the next picture */
	self->level = -1;
}

void
_lrg_person_component_push_bone (LrgPersonComponent *self,
                                 guint               bone,
                                 const gfloat       *spin)
{
	Push  push = { 0, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
	guint k;

	if (bone >= self->n_bones || !isfinite (spin[0] + spin[1] + spin[2]))
		return;
	push.bone = bone;
	for (k = 0; k < 3; k++)
		push.spin[k] = CLAMP (spin[k] * 57.29578f, -900.0f, 900.0f);
	if (self->pushes == NULL)
		self->pushes = g_array_new (FALSE, FALSE, sizeof (Push));
	if (self->pushes->len < 64)
		g_array_append_val (self->pushes, push);
}

void
_lrg_person_component_set_feet (LrgPersonComponent *self,
                                LrgPersonFeetFunc   func,
                                gpointer            data)
{
	self->feet = func;
	self->feet_data = data;
}

void
_lrg_person_component_set_arms (LrgPersonComponent *self,
                                LrgPersonFeetFunc   func,
                                gpointer            data)
{
	self->arms = func;
	self->arms_data = data;
}

void
_lrg_person_component_grip (LrgPersonComponent *self,
                            guint               side,
                            const PersonGrip   *grip)
{
	const gint        limb = _lrg_rig_find_limb (self->rig, side == 0 ? "hand.L" : "hand.R");
	const gfloat      s = side == 0 ? -1.0f : 1.0f;
	LrgBonePose       inverse;
	LrgBonePose       at;
	const LrgRigBone *hand;
	guint             n;
	guint             k;
	gfloat            along[3], want[3], palm[3], rest[3], target[3], bar[3], q[4], len = 0.0f;

	if (limb < 0 || !(grip->weight > 0.0f))
		return;
	/* into the space of the body */
	pose_inverse (&self->root, &inverse);
	lrg_bone_pose_set_identity (&at);
	memcpy (&at.position_x, grip->at, 3 * sizeof (gfloat));
	pose_compose (&inverse, &at, &at);
	memcpy (bar, &at.position_x, sizeof bar);
	quat_rotate (&inverse.rotation_x, grip->along, along);
	quat_rotate (&inverse.rotation_x, grip->want, want);
	quat_rotate (&inverse.rotation_x, grip->palm, palm);
	hand = &_lrg_rig_get_bones (self->rig, &n)[g_array_index (self->rig->limbs, LrgRigLimb, (guint) limb).bones[2]];
	for (k = 0; k < 3; k++)
	{
		rest[k] = hand->to[k] - hand->at[k];
		len += rest[k] * rest[k];
	}
	for (k = 0; k < 3; k++)
		rest[k] /= MAX (sqrtf (len), 1e-6f);
	turn_hand (rest, want, s, palm, q);
	/* the palm lies against the bar, the wrist most of a palm behind it */
	for (k = 0; k < 3; k++)
		target[k] = bar[k] - want[k] * 0.075f - palm[k] * (grip->thick + 0.018f);
	{
		const gboolean told = grip->elbow[0] != 0.0f || grip->elbow[1] != 0.0f || grip->elbow[2] != 0.0f;
		gfloat         pole[3];

		quat_rotate (&inverse.rotation_x, grip->elbow, pole);
		_lrg_rig_reach (self->rig, (guint) limb, target, told ? pole : NULL, q, grip->weight, self->local, self->world);
	}
	close_hand (self, (guint) limb, bar, along, want, grip->thick, grip->weight, grip->finger ? ALL_FINGERS & ~INDEX_FINGER : ALL_FINGERS);
	if (grip->finger)
	{
		memcpy (&at.position_x, grip->trigger, 3 * sizeof (gfloat));
		at.rotation_x = at.rotation_y = at.rotation_z = 0.0f;
		at.rotation_w = 1.0f;
		pose_compose (&inverse, &at, &at);
		/* a trigger stands up in the gun, whatever way the grip leans */
		quat_rotate (&inverse.rotation_x, grip->upright, along);
		lift_index (self, (guint) limb, &at.position_x, along, grip->weight);
		close_hand (self, (guint) limb, &at.position_x, along, want, 0.004f, grip->weight, INDEX_FINGER);
	}
}

void
_lrg_person_component_set_taken (LrgPersonComponent *self,
                                 LrgPersonTakeFunc   func,
                                 gpointer            data)
{
	self->taken = func;
	self->taken_data = data;
}

LrgRig *
_lrg_person_component_peek (LrgPersonComponent *self,
                            const LrgBonePose **out_local,
                            LrgBonePose        *out_root,
                            gfloat             *out_velocity)
{
	if (self->rig == NULL || self->local == NULL || !self->has_last)
		return NULL;
	*out_local = self->local;
	*out_root = self->root;
	memcpy (out_velocity, self->way, sizeof self->way);
	return self->rig;
}

void
_lrg_person_component_settle (LrgPersonComponent *self)
{
	/* as after it was put somewhere: the next way is measured from there */
	self->has_last = FALSE;
}

void
_lrg_person_component_set_skin (LrgPersonComponent       *self,
                                const LrgPersonSkinClass *klass,
                                gpointer                  data)
{
	self->skin = klass;
	self->skin_data = data;
}

LrgSkinnedModelComponent *
_lrg_person_component_get_model (LrgPersonComponent *self)
{
	return self->model;
}

void
_lrg_person_component_set_wears (LrgPersonComponent *self,
                                 const gchar        *name,
                                 gfloat              spare,
                                 const gfloat       *tilt,
                                 const gfloat       *place)
{
	if (g_strcmp0 (self->wears, name) == 0 && self->wears_spare == spare && memcmp (self->wears_tilt, tilt, sizeof self->wears_tilt) == 0 &&
	    memcmp (self->wears_place, place, sizeof self->wears_place) == 0)
		return;
	g_set_str (&self->wears, name);
	self->wears_spare = spare;
	memcpy (self->wears_tilt, tilt, sizeof self->wears_tilt);
	memcpy (self->wears_place, place, sizeof self->wears_place);
	drop_body (self);
	if (lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
		begin_body (self);
}

void
_lrg_person_component_take_off (LrgPersonComponent *self,
                                guint               part,
                                gboolean            off,
                                gfloat              flat_time)
{
	guint i;

	if (self->person == NULL || part >= 64)
		return;
	if (off)
		self->taken_off |= G_GUINT64_CONSTANT (1) << part;
	else
		self->taken_off &= ~(G_GUINT64_CONSTANT (1) << part);
	/* hair is up again when nothing is left that presses it */
	self->bareheaded = self->taken_off != 0;
	for (i = 0; i < lrg_person_get_n_parts (self->person); i++)
	{
		LrgHeadwear *one = lrg_person_get_part_headwear (self->person, i);

		if (one != NULL && one->presses && (i >= 64 || (self->taken_off >> i & 1u) == 0))
			self->bareheaded = FALSE;
	}
	self->flat_time = flat_time;
	/* shown again as it is now */
	self->level = -1;
}

void
_lrg_person_component_get_wind (LrgPersonComponent *self,
                                gfloat             *out)
{
	memcpy (out, self->wind, sizeof self->wind);
}

gfloat
_lrg_person_component_get_flat (LrgPersonComponent *self)
{
	return _lrg_person_hair_get_flat (self->hair);
}

PersonHair *
_lrg_person_component_get_hair (LrgPersonComponent *self)
{
	return self->hair;
}
