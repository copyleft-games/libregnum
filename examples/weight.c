/* weight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things weigh what they are made of: the same cube in eight materials, a towel on a
 * scale, a pillow and a brick, a shelf that is filled, and what one person can push.
 * Every number that is shown comes from the engine while it runs.
 *
 *   weight                               all scenes in a window
 *   weight --scene 3                     one of them
 *   weight --scene 3 --film three.mp4    a film of it, with three.mp4.wav beside
 *   weight --scene 3 --picture 4 a.png   one moment
 *   weight --bench                       what it costs
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define WIDTH  (1280)
#define HEIGHT (720)
#define RATE   (48000u)
#define G      (9.80665)
#define N_SCENES (5u)
/* the one gain of all sound: this many pascal at the camera are a full sample */
#define FULL_SCALE (70.0)

typedef struct
{
	GrlWindow          *window;
	LrgWorld3DRenderer *renderer;
	GrlRenderTexture   *target;
	LrgWorld3D         *world;
	FILE               *pipe;
	Font                font;
	Font                small;
	const gchar        *data;
	guint               scene;
	guint               frame;
	gdouble             time;
	gfloat              eye[3];
	GArray             *sound;          /* gfloat, mono */
	gdouble             loudest;

	/* of the scenes */
	LrgEntity3D        *things[64];
	LrgEntity3D        *limbs[16];
	LrgPusher          *man;
	LrgConditionKinds  *kinds;
	LrgCondition       *been;
	gdouble             numbers[16];
	gdouble             back[8];
	gdouble             fell[8];
	gchar               line[4][160];
} Stage;

/* ==========================================================================
 * Things
 * ========================================================================== */

static void
paint (LrgMeshRendererComponent *drawn,
       const gfloat             *color,
       gfloat                    roughness,
       gfloat                    metallic)
{
	g_autoptr(LrgMaterial) look = lrg_material_new ();

	lrg_material_set_base_color (look, color[0], color[1], color[2], color[3]);
	lrg_material_set_roughness (look, roughness);
	lrg_material_set_metallic (look, metallic);
	lrg_mesh_renderer_component_set_material (drawn, G_OBJECT (look));
}

/* a box that is seen; with @made_of also one that weighs */
static LrgEntity3D *
add_box (Stage        *stage,
         const gchar  *name,
         const gfloat *at,
         const gfloat *size,
         const gfloat *color,
         gfloat        roughness,
         gfloat        metallic,
         const gchar  *made_of,
         gint          kind)
{
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgEntity3D                        *entity = lrg_entity3d_new ();

	lrg_entity3d_set_name (entity, name);
	g_object_set (drawn, "size-x", size[0], "size-y", size[1], "size-z", size[2], NULL);
	paint (drawn, color, roughness, metallic);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	if (made_of != NULL)
	{
		g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", size[0] / 2, "half-extent-y", size[1] / 2,
		                                                        "half-extent-z", size[2] / 2, NULL);
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new ((LrgDynamicsBodyKind) kind);
		g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new (made_of);

		lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	}
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (stage->world, entity);
	g_object_unref (entity);          /* the world has it */
	return entity;
}

static LrgWeightComponent *
weight_of (LrgEntity3D *entity)
{
	return LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT));
}

static LrgRigidBodyComponent *
body_of (LrgEntity3D *entity)
{
	return LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
}

static LrgEntity3D *
add_shape (Stage            *stage,
           LrgPrimitiveType  kind,
           const gfloat     *color,
           gfloat            roughness)
{
	g_autoptr(LrgMeshRendererComponent) drawn = lrg_mesh_renderer_component_new_primitive (kind);
	LrgEntity3D                        *entity = lrg_entity3d_new ();

	paint (drawn, color, roughness, 0.0f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (drawn));
	lrg_world3d_add_entity (stage->world, entity);
	g_object_unref (entity);
	return entity;
}

/* a round bar from @a to @b */
static void
put_bar (LrgEntity3D  *bar,
         const gfloat *a,
         const gfloat *b,
         gfloat        radius)
{
	LrgComponent *drawn = lrg_entity3d_get_component (bar, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const gfloat  d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gfloat  length = MAX (sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1e-4f);
	const gfloat  middle[3] = { (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2 };
	gfloat        axis[3] = { d[2], 0.0f, -d[0] };       /* y cross d */
	gfloat        q[4] = { 0, 0, 0, 1 };

	if (hypotf (axis[0], axis[2]) > 1e-6f)
		lrg_math3d_quat_from_axis_angle (axis, acosf (CLAMP (d[1] / length, -1.0f, 1.0f)), q);
	g_object_set (drawn, "radius", radius, "height", length, NULL);
	lrg_entity3d_set_position (bar, middle);
	lrg_entity3d_set_rotation (bar, q);
}

static void
put_ball (LrgEntity3D  *ball,
          const gfloat *at,
          gfloat        radius)
{
	g_object_set (lrg_entity3d_get_component (ball, LRG_TYPE_MESH_RENDERER_COMPONENT), "radius", radius, NULL);
	lrg_entity3d_set_position (ball, at);
}

static void
look_from (Stage        *stage,
           const gfloat *from,
           const gfloat *to)
{
	LrgEntity3D *camera = lrg_world3d_find_by_name (stage->world, "Camera");
	const gfloat d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat axis_x[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat axis_y[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       up[4], round[4], q[4], m[16];

	lrg_math3d_quat_from_axis_angle (axis_x, atan2f (d[1], hypotf (d[0], d[2])), up);
	lrg_math3d_quat_from_axis_angle (axis_y, atan2f (-d[0], -d[2]), round);
	lrg_math3d_quat_multiply (round, up, q);
	lrg_math3d_compose_quat (from, q, one, m);
	lrg_entity3d_set_local_matrix (camera, m);
	memcpy (stage->eye, from, sizeof stage->eye);
}

/* what an entity presses on another with, N */
static gdouble
load_between (Stage       *stage,
              LrgEntity3D *a,
              LrgEntity3D *b)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (stage->world);
	const guint       ia = lrg_rigid_body_component_get_body_id (body_of (a));
	const guint       ib = lrg_rigid_body_component_get_body_id (body_of (b));
	gdouble           sum = 0.0;
	guint             i;

	for (i = 0; i < lrg_dynamics_world_get_contact_count (physics); i++)
	{
		LrgDynamicsContact c;

		if (lrg_dynamics_world_get_contact_info (physics, i, &c, NULL) &&
		    ((c.body_a == ia && c.body_b == ib) || (c.body_a == ib && c.body_b == ia)))
			sum += c.normal_impulse / stage->numbers[15];
	}
	return sum;
}

/* ==========================================================================
 * 1: eight cubes
 * ========================================================================== */

static const struct
{
	const gchar *of;
	const gchar *name;
	gfloat       color[4];
	gfloat       roughness;
	gfloat       metallic;
} cubes[8] = {
	{ "balsa", "Balsa", { 0.80f, 0.66f, 0.45f, 1 }, 0.8f, 0 },
	{ "oak", "Oak", { 0.52f, 0.33f, 0.17f, 1 }, 0.6f, 0 },
	{ "ice", "Ice, -10 C", { 0.70f, 0.85f, 0.93f, 1 }, 0.12f, 0 },
	{ "concrete", "Concrete", { 0.50f, 0.50f, 0.48f, 1 }, 0.95f, 0 },
	{ "aluminium", "Aluminium", { 0.80f, 0.82f, 0.85f, 1 }, 0.45f, 0.25f },
	{ "mild-steel", "Steel", { 0.46f, 0.50f, 0.56f, 1 }, 0.40f, 0.35f },
	{ "lead", "Lead", { 0.20f, 0.21f, 0.25f, 1 }, 0.65f, 0.2f },
	{ "gold", "Gold", { 0.98f, 0.70f, 0.18f, 1 }, 0.30f, 0.4f }
};

#define CUBE (0.12f)

static gdouble
drop_time (guint i)
{
	return 1.2 + 0.9 * i;
}

static void
cubes_begin (Stage *stage)
{
	const gfloat size[3] = { CUBE, CUBE, CUBE };
	guint        i;

	for (i = 0; i < 8; i++)
	{
		const gfloat at[3] = { ((gfloat) i - 3.5f) * 0.30f, 0.95f, 0.0f };

		stage->things[i] = add_box (stage, cubes[i].of, at, size, cubes[i].color, cubes[i].roughness, cubes[i].metallic, cubes[i].of, LRG_DYNAMICS_BODY_KINEMATIC);
		if (g_str_equal (cubes[i].of, "ice"))
			g_object_set (weight_of (stage->things[i]), "temperature", 263.15, NULL);
	}
}

static gboolean
cubes_step (Stage *stage)
{
	const gfloat from[3] = { 0.0f, 0.95f, 2.70f };
	const gfloat to[3] = { 0.0f, 0.50f, 0.0f };
	guint        i;

	look_from (stage, from, to);
	for (i = 0; i < 8; i++)
		if (stage->time >= drop_time (i) && lrg_rigid_body_component_get_body_kind (body_of (stage->things[i])) == LRG_DYNAMICS_BODY_KINEMATIC)
			lrg_rigid_body_component_set_body_kind (body_of (stage->things[i]), LRG_DYNAMICS_BODY_DYNAMIC);
	/* how far each comes back up: the highest it is after it has been down */
	for (i = 0; i < 8; i++)
	{
		gfloat p[3];

		lrg_entity3d_get_position (stage->things[i], p);
		if (stage->time > drop_time (i) + 0.25 && p[1] < CUBE / 2 + 0.03f && stage->back[i] < 0.0)
			stage->back[i] = 0.0;
		if (stage->back[i] >= 0.0)
			stage->back[i] = MAX (stage->back[i], stage->fell[i] <= p[1] ? p[1] - CUBE / 2 : 0.0);
		stage->fell[i] = p[1];
	}
	g_strlcpy (stage->line[0], "One cube of 12 cm, eight materials", sizeof stage->line[0]);
	g_strlcpy (stage->line[1], "Nobody typed in a mass: it is volume by density. Dropped by 0.9 m onto oak; how far each comes back up follows from both materials.", sizeof stage->line[1]);
	return stage->time < 11.0;
}

/* ==========================================================================
 * 2: a towel
 * ========================================================================== */

enum
{
	SCALE = 0,
	TOWEL = 1,
	WATER = 2,
	DROPS = 3,
	FOLDS = 10
};

#define N_FOLDS (5u)
#define TOWEL_X (0.30f)
#define TOWEL_Y (0.056f)
#define TOWEL_Z (0.22f)
/* kg/m2 of cloth: the towel as one face of 1.6 m2 */
#define CLOTH   (0.505)

static void
towel_begin (Stage *stage)
{
	const gfloat plate[3] = { 0.55f, 0.06f, 0.42f }, plate_at[3] = { 0.0f, 0.03f, 0.0f };
	const gfloat towel[3] = { TOWEL_X, TOWEL_Y, TOWEL_Z }, towel_at[3] = { 0.0f, 0.22f, 0.0f };
	const gfloat white[4] = { 0.87f, 0.88f, 0.89f, 1 }, cloth[4] = { 0.86f, 0.62f, 0.45f, 1 }, water[4] = { 0.45f, 0.68f, 0.85f, 1 };

	stage->things[SCALE] = add_box (stage, "Scale", plate_at, plate, white, 0.35f, 0.0f, "mild-steel 2 mm", LRG_DYNAMICS_BODY_STATIC);
	stage->things[TOWEL] = add_box (stage, "Towel", towel_at, towel, cloth, 0.95f, 0.0f, "towelling", LRG_DYNAMICS_BODY_DYNAMIC);
	if (stage->kinds == NULL)
		stage->kinds = lrg_condition_kinds_new ();
	g_clear_pointer (&stage->been, lrg_condition_free);
	stage->been = lrg_condition_new (stage->kinds, 220.0 * TOWEL_X * TOWEL_Y * TOWEL_Z / CLOTH, 0.0);
	stage->things[WATER] = add_shape (stage, LRG_PRIMITIVE_CYLINDER, water, 0.1f);
	for (guint i = 0; i < 6; i++)
		stage->things[DROPS + i] = add_shape (stage, LRG_PRIMITIVE_ICO_SPHERE, water, 0.1f);
	/* seen as it is folded */
	for (guint i = 0; i < N_FOLDS; i++)
		stage->things[FOLDS + i] = add_box (stage, "Fold", towel_at, towel, cloth, 0.95f, 0.0f, NULL, 0);
	g_object_set (lrg_entity3d_get_component (stage->things[TOWEL], LRG_TYPE_MESH_RENDERER_COMPONENT), "size-x", TOWEL_X * 0.9f, "size-y", TOWEL_Y * 0.9f, "size-z", TOWEL_Z * 0.9f, NULL);
}

static void
towel_color (Stage  *stage,
             gdouble wet)
{
	/* water in the pores: less light comes back */
	const gfloat dark = (gfloat) (1.0 - 0.42 * MIN (wet / 1.2, 1.0));
	const gfloat color[4] = { 0.86f * dark, 0.62f * dark, 0.45f * dark, 1 };

	const gfloat shade[4] = { color[0] * 0.8f, color[1] * 0.8f, color[2] * 0.8f, 1 };
	guint        i;

	paint (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (stage->things[TOWEL], LRG_TYPE_MESH_RENDERER_COMPONENT)), shade, 0.95f, 0.0f);
	for (i = 0; i < N_FOLDS; i++)
		paint (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (stage->things[FOLDS + i], LRG_TYPE_MESH_RENDERER_COMPONENT)), color,
		       0.95f - 0.45f * (gfloat) MIN (wet / 3.0, 1.0), 0.0f);
}

static gboolean
towel_step (Stage *stage)
{
	const gfloat from[3] = { 0.45f, 0.60f, 1.15f }, to[3] = { 0.05f, 0.17f, 0.0f };
	const gdouble t = stage->time;
	const gfloat  far_down[3] = { 0, -9, 0 };
	LrgEntity3D  *towel = stage->things[TOWEL];
	LrgComponent *drawn = lrg_entity3d_get_component (towel, LRG_TYPE_MESH_RENDERER_COMPONENT);
	gdouble       wet = 0.0;
	gdouble       squeeze = 0.0;
	guint         i;

	look_from (stage, from, to);
	if (t > 3.5)
		wet = 3.0 * CLAMP ((t - 3.5) / 3.0, 0.0, 1.0);
	/* taken up, wrung, put back */
	if (t > 8.5 && t < 12.5)
	{
		const gdouble up = CLAMP ((t - 8.5) / 0.8, 0.0, 1.0) * CLAMP ((12.5 - t) / 0.8, 0.0, 1.0);
		gfloat        at[3] = { 0.0f, 0.060f + TOWEL_Y / 2 + 0.34f * (gfloat) (up * up * (3 - 2 * up)), 0.0f };

		if (lrg_rigid_body_component_get_body_kind (body_of (towel)) != LRG_DYNAMICS_BODY_KINEMATIC)
			lrg_rigid_body_component_set_body_kind (body_of (towel), LRG_DYNAMICS_BODY_KINEMATIC);
		lrg_entity3d_set_position (towel, at);
		squeeze = CLAMP ((t - 9.3) / 0.8, 0.0, 1.0) * CLAMP ((11.9 - t) / 0.5, 0.0, 1.0);
	}
	else if (t >= 12.5 && lrg_rigid_body_component_get_body_kind (body_of (towel)) == LRG_DYNAMICS_BODY_KINEMATIC)
		lrg_rigid_body_component_set_body_kind (body_of (towel), LRG_DYNAMICS_BODY_DYNAMIC);
	if (t > 9.3)
		wet = 3.0 - 2.1 * CLAMP ((t - 9.3) / 2.2, 0.0, 1.0);
	/* what it has been through: so much water by square metre of cloth */
	lrg_condition_set (stage->been, (guint) lrg_condition_kinds_find_channel (stage->kinds, LRG_CONDITION_WATER), wet * CLOTH);
	lrg_weight_component_set_condition (weight_of (towel), stage->kinds, stage->been);
	wet = lrg_condition_get (stage->been, (guint) lrg_condition_kinds_find_channel (stage->kinds, LRG_CONDITION_WATER)) / CLOTH;
	g_object_set (drawn, "size-y", TOWEL_Y * (0.9f - 0.6f * (gfloat) squeeze), "size-z", 0.8f * (TOWEL_Z - 0.16f * (gfloat) squeeze), NULL);
	{
		gfloat at[3];

		lrg_entity3d_get_position (towel, at);
		for (i = 0; i < N_FOLDS; i++)
		{
			const gfloat angle = 0.5f * (gfloat) squeeze * ((gfloat) i - 2.0f);
			const gfloat axis[3] = { 1, 0, 0 };
			const gfloat high = TOWEL_Y / N_FOLDS;
			gfloat       p[3] = { at[0] + 0.004f * (gfloat) sin (i * 2.4), at[1] + ((gfloat) i - 2.0f) * high * (1.0f - 0.5f * (gfloat) squeeze), at[2] + 0.003f * (gfloat) cos (i * 1.7) };
			gfloat       q[4];

			lrg_math3d_quat_from_axis_angle (axis, angle, q);
			g_object_set (lrg_entity3d_get_component (stage->things[FOLDS + i], LRG_TYPE_MESH_RENDERER_COMPONENT), "size-x", TOWEL_X + 0.08f * (gfloat) squeeze,
			              "size-y", high * 0.86f, "size-z", TOWEL_Z - 0.15f * (gfloat) squeeze, NULL);
			lrg_entity3d_set_position (stage->things[FOLDS + i], p);
			lrg_entity3d_set_rotation (stage->things[FOLDS + i], q);
		}
	}
	towel_color (stage, wet);

	if (t > 3.45 && t < 6.5)
	{
		const gfloat a[3] = { 0.02f, 1.2f, 0.0f }, b[3] = { 0.02f, 0.12f, 0.0f };

		put_bar (stage->things[WATER], a, b, 0.009f);
	}
	else
		lrg_entity3d_set_position (stage->things[WATER], far_down);
	for (i = 0; i < 6; i++)
	{
		const gdouble fall = fmod (t * 2.6 + i * 0.37, 1.0) * 0.30;
		gfloat        p[3] = { (gfloat) (0.05 * sin (i * 2.1)), 0.0f, (gfloat) (0.03 * cos (i * 3.7)) };

		lrg_entity3d_get_position (towel, p);
		p[0] += (gfloat) (0.09 * sin (i * 2.1));
		p[2] += (gfloat) (0.03 * cos (i * 3.7));
		p[1] -= 0.04f + (gfloat) (0.5 * G * fall * fall);
		if (squeeze > 0.3 && t < 11.6 && p[1] > 0.06f)
			put_ball (stage->things[DROPS + i], p, 0.007f);
		else
			lrg_entity3d_set_position (stage->things[DROPS + i], far_down);
	}
	/* what the scale shows is what presses on it, calmed down as scales do */
	stage->numbers[0] += (load_between (stage, stage->things[SCALE], towel) / G - stage->numbers[0]) * 0.12;
	g_strlcpy (stage->line[0], t < 3.5 ? "A towel, dry" : t < 6.5 ? "Water runs in" : t < 8.5 ? "Soaked" : t < 12.5 ? "Wrung" : "Damp", sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "Cloth %.2f kg, water in it %.2f kg. The scale shows what the towel presses on it with.",
	            lrg_weight_component_get_mass (weight_of (towel)) / (1.0 + wet), lrg_weight_component_get_mass (weight_of (towel)) * wet / (1.0 + wet));
	return t < 15.5;
}

/* ==========================================================================
 * 3: a pillow and a brick
 * ========================================================================== */

enum
{
	BOARD = 0,
	BRICK = 1,
	PILLOW = 2,
	BUCKET = 3,
	POST_A = 4,
	POST_B = 5,
	STREAM = 6,
	SURFACE = 7,
	GAUGE = 8
};

static void
seesaw_begin (Stage *stage)
{
	const gfloat board[3] = { 2.6f, 0.03f, 0.40f }, board_at[3] = { 0, 0.55f, 0 };
	const gfloat brick[3] = { 0.24f, 0.071f, 0.115f }, brick_at[3] = { 0.95f, 0.603f, 0 };
	const gfloat pillow[3] = { 0.44f, 0.12f, 0.36f }, pillow_at[3] = { -0.70f, 0.63f, 0 };
	const gfloat bucket[3] = { 0.20f, 0.20f, 0.20f }, bucket_at[3] = { -1.12f, 0.67f, 0 };
	const gfloat post[3] = { 0.06f, 1.02f, 0.05f }, post_a[3] = { 0, 0.51f, 0.27f }, post_b[3] = { 0, 0.51f, -0.27f };
	const gfloat wood[4] = { 0.76f, 0.58f, 0.36f, 1 }, clay[4] = { 0.62f, 0.25f, 0.17f, 1 }, linen[4] = { 0.90f, 0.90f, 0.93f, 1 };
	const gfloat tin[4] = { 0.62f, 0.66f, 0.70f, 1 }, dark[4] = { 0.25f, 0.26f, 0.28f, 1 }, water[4] = { 0.45f, 0.68f, 0.85f, 1 };

	stage->things[BOARD] = add_box (stage, "Board", board_at, board, wood, 0.7f, 0, "pine", LRG_DYNAMICS_BODY_DYNAMIC);
	stage->things[BRICK] = add_box (stage, "Brick", brick_at, brick, clay, 0.95f, 0, "brick", LRG_DYNAMICS_BODY_DYNAMIC);
	stage->things[PILLOW] = add_box (stage, "Pillow", pillow_at, pillow, linen, 0.95f, 0, "cotton 0.5 mm, down", LRG_DYNAMICS_BODY_DYNAMIC);
	stage->things[BUCKET] = add_box (stage, "Can", bucket_at, bucket, tin, 0.35f, 0.9f, "mild-steel 0.5 mm", LRG_DYNAMICS_BODY_DYNAMIC);
	stage->things[POST_A] = add_box (stage, "Post", post_a, post, dark, 0.5f, 0.8f, NULL, 0);
	stage->things[POST_B] = add_box (stage, "Post", post_b, post, dark, 0.5f, 0.8f, NULL, 0);
	stage->things[STREAM] = add_shape (stage, LRG_PRIMITIVE_CYLINDER, water, 0.1f);
	stage->things[SURFACE] = add_box (stage, "Plate", post_a, (const gfloat[3]) { 0.05f, 0.46f, 0.012f }, tin, 0.4f, 0.9f, NULL, 0);
	stage->things[GAUGE] = add_box (stage, "Gauge", post_a, (const gfloat[3]) { 0.12f, 0.01f, 0.004f }, water, 0.2f, 0, NULL, 0);
	g_object_set (weight_of (stage->things[BUCKET]), "filling", "water", "filling-level", 0.0, NULL);
	stage->numbers[1] = 0.0;
}

/* its turn about the hinge, N m, by what a thing weighs and where it lies */
static gdouble
turn_of (Stage *stage,
         guint  thing)
{
	gfloat p[3];

	lrg_entity3d_get_world_position (stage->things[thing], p);
	return lrg_weight_component_get_mass (weight_of (stage->things[thing])) * G * p[0];
}

static gboolean
seesaw_step (Stage *stage)
{
	const gfloat      from[3] = { 0.0f, 1.05f, 3.2f }, to[3] = { 0.0f, 0.50f, 0.0f };
	const gfloat      pivot[3] = { 0.0f, 0.99f, 0.0f }, axis[3] = { 0, 0, 1 }, far_down[3] = { 0, -9, 0 };
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (stage->world);
	gfloat            q[4];
	gdouble           lean, left, right;
	gfloat            can[3];

	look_from (stage, from, to);
	/* the board hangs in a hinge above it, once its body is there */
	if (stage->numbers[1] == 0.0 && lrg_rigid_body_component_get_body_id (body_of (stage->things[BOARD])) != LRG_PHYSICS_NO_BODY)
	{
		g_autoptr(LrgJoint) hinge = lrg_joint_new_hinge (physics, lrg_rigid_body_component_get_body_id (body_of (stage->things[BOARD])), LRG_DYNAMICS_WORLD_BODY, pivot, axis, NULL);

		lrg_joint_set_limits (hinge, LRG_JOINT_AXIS_ROTATION_X, -0.20f, 0.20f);
		lrg_joint_set_friction (hinge, LRG_JOINT_AXIS_ROTATION_X, 0.6f);
		lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (hinge), NULL, NULL);
		stage->numbers[1] = 1.0;
	}
	lrg_entity3d_get_rotation (stage->things[BOARD], q);
	lean = 2.0 * atan2 (q[2], q[3]);
	left = turn_of (stage, PILLOW) + turn_of (stage, BUCKET);
	right = turn_of (stage, BRICK);
	/* the hangers of the board */
	{
		const gfloat s = (gfloat) sin (lean), c = (gfloat) cos (lean);
		const gfloat at[3] = { 0.23f * s, 0.99f - 0.23f * c, 0.225f };

		lrg_entity3d_set_position (stage->things[SURFACE], at);
		lrg_entity3d_set_rotation (stage->things[SURFACE], q);
	}
	lrg_entity3d_get_world_position (stage->things[BUCKET], can);
	{
		/* a window in the can: how high the water stands */
		const gfloat level = 0.19f * (gfloat) lrg_weight_get_level (lrg_weight_component_get_weight (weight_of (stage->things[BUCKET])), 0);
		const gfloat s = (gfloat) sin (lean), c = (gfloat) cos (lean);
		const gfloat off = -0.095f + level / 2;
		const gfloat at[3] = { can[0] - s * off, can[1] + c * off, can[2] + 0.101f };

		g_object_set (lrg_entity3d_get_component (stage->things[GAUGE], LRG_TYPE_MESH_RENDERER_COMPONENT), "size-y", MAX (level, 0.002f), NULL);
		lrg_entity3d_set_position (stage->things[GAUGE], at);
		lrg_entity3d_set_rotation (stage->things[GAUGE], q);
	}
	if (stage->time > 5.0 && -left < right)
	{
		const gfloat a[3] = { can[0], 1.8f, 0 }, b[3] = { can[0], can[1] + 0.09f, 0 };

		lrg_weight_pour (lrg_weight_component_get_weight (weight_of (stage->things[BUCKET])), 0, 0.42 * stage->numbers[14]);
		put_bar (stage->things[STREAM], a, b, 0.006f);
		stage->numbers[2] = stage->time;
	}
	else
		lrg_entity3d_set_position (stage->things[STREAM], far_down);
	g_strlcpy (stage->line[0], stage->time < 5.0 ? "A pillow and a brick" : stage->numbers[2] == stage->time ? "Water runs into the can beside the pillow ..." : "... until both sides turn the board alike", sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "Left %.1f N m (pillow %.2f kg, can and water %.2f kg)   Right %.1f N m (brick %.2f kg)   Lean %.1f degrees", -left,
	            lrg_weight_component_get_mass (weight_of (stage->things[PILLOW])), lrg_weight_component_get_mass (weight_of (stage->things[BUCKET])), right,
	            lrg_weight_component_get_mass (weight_of (stage->things[BRICK])), -lean * 180.0 / G_PI);
	return stage->time < 17.0;
}

/* ==========================================================================
 * 4: a shelf
 * ========================================================================== */

#define N_BOOKS   (26u)
#define N_PLANKS  (28u)
#define SHELF     (1.60f)

static const gfloat spines[6][4] = {
	{ 0.45f, 0.12f, 0.11f, 1 }, { 0.12f, 0.24f, 0.38f, 1 }, { 0.17f, 0.32f, 0.20f, 1 }, { 0.72f, 0.58f, 0.32f, 1 }, { 0.26f, 0.18f, 0.30f, 1 }, { 0.78f, 0.76f, 0.70f, 1 }
};

static void
shelf_begin (Stage *stage)
{
	const gfloat wood[4] = { 0.74f, 0.55f, 0.34f, 1 }, side[4] = { 0.55f, 0.40f, 0.25f, 1 };
	guint        i;

	for (i = 0; i < N_PLANKS; i++)
	{
		const gfloat size[3] = { SHELF / N_PLANKS + 0.002f, 0.018f, 0.26f }, at[3] = { 0, 0.9f, 0 };

		stage->things[i] = add_box (stage, "Shelf", at, size, wood, 0.7f, 0, NULL, 0);
	}
	for (i = 0; i < 2; i++)
	{
		const gfloat size[3] = { 0.03f, 1.5f, 0.28f }, at[3] = { (i == 0 ? -1.0f : 1.0f) * (SHELF / 2 + 0.015f), 0.75f, 0 };

		add_box (stage, "Side", at, size, side, 0.7f, 0, NULL, 0);
	}
	for (i = 0; i < N_BOOKS; i++)
	{
		const gfloat thick = 0.045f + 0.013f * (gfloat) ((i * 7) % 3);
		const gfloat size[3] = { thick, 0.24f + 0.02f * (gfloat) ((i * 5) % 3), 0.18f }, at[3] = { 0, -9, 0 };
		g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (size[0] / 2, size[1] / 2, size[2] / 2);
		g_autoptr(LrgWeight)       weight = lrg_weight_new_simple (shape, "paper", NULL);
		LrgEntity3D               *book = add_box (stage, "Book", at, size, spines[(i * 5) % 6], 0.7f, 0, NULL, 0);

		stage->things[N_PLANKS + i] = book;
		g_object_set_data_full (G_OBJECT (book), "weight", g_object_ref (weight), g_object_unref);
	}
}

static gboolean
shelf_step (Stage *stage)
{
	const gfloat         from[3] = { 0.55f, 1.12f, 2.35f }, to[3] = { 0.0f, 0.93f, 0.0f };
	g_autoptr(LrgLayers) pine = lrg_layers_new_from_text ("pine", NULL);
	const gboolean       thick = stage->time > 12.5;
	const gdouble        depth = thick ? 0.036 : 0.018;
	const guint          n = (guint) CLAMP ((stage->time - 1.5) / 0.3, 0.0, (gdouble) N_BOOKS);
	gdouble              kg = 0.0;
	gfloat               x = -SHELF / 2 + 0.01f;
	LrgShelf             shelf;
	guint                i;

	look_from (stage, from, to);
	for (i = 0; i < n; i++)
	{
		LrgMass m;

		lrg_weight_get_mass (g_object_get_data (G_OBJECT (stage->things[N_PLANKS + i]), "weight"), &m);
		kg += m.mass;
	}
	lrg_shelf_init (&shelf, pine, SHELF, 0.26, depth, kg, G);
	/* a board does not jump: it follows within a few swings */
	stage->numbers[4] += (stage->numbers[3] = (shelf.sag - stage->numbers[5]) * 900.0 - stage->numbers[4] * 24.0) * stage->numbers[14];
	stage->numbers[5] += stage->numbers[4] * stage->numbers[14];
	/* its line under an even load: 16/5 (s - 2 s^3 + s^4) of the sag in the middle */
#define SAG(at_) ((gfloat) (stage->numbers[5] * 3.2 * ((at_) * (1.0 - (at_) * (at_) * (2.0 - (at_))))))
	for (i = 0; i < N_PLANKS; i++)
	{
		const gdouble s = (i + 0.5) / N_PLANKS;
		const gfloat  at[3] = { (gfloat) (s - 0.5) * SHELF, 0.9f - SAG (s) - (gfloat) depth / 2, 0 };
		const gfloat  axis[3] = { 0, 0, 1 };
		gfloat        q[4];

		lrg_math3d_quat_from_axis_angle (axis, -(SAG (s + 0.01) - SAG (s - 0.01)) / (0.02f * SHELF), q);
		g_object_set (lrg_entity3d_get_component (stage->things[i], LRG_TYPE_MESH_RENDERER_COMPONENT), "size-y", (gfloat) depth, NULL);
		lrg_entity3d_set_position (stage->things[i], at);
		lrg_entity3d_set_rotation (stage->things[i], q);
	}
	for (i = 0; i < n; i++)
	{
		const gfloat  width = 0.045f + 0.013f * (gfloat) ((i * 7) % 3), high = 0.24f + 0.02f * (gfloat) ((i * 5) % 3);
		const gdouble s = (x + width / 2) / SHELF + 0.5;
		const gdouble in = CLAMP ((stage->time - 1.5 - 0.3 * i) / 0.25 - 1.0, 0.0, 1.0);
		const gfloat  at[3] = { x + width / 2, 0.9f - SAG (s) + high / 2, 0.5f * (gfloat) ((1.0 - in) * (1.0 - in)) };

		lrg_entity3d_set_position (stage->things[N_PLANKS + i], at);
		x += width + 0.003f;
	}
	g_snprintf (stage->line[0], sizeof stage->line[0], "%s", thick ? "The same books on a board twice as thick" : "A pine shelf of 1.6 m, 18 mm thick, filled with books");
	g_snprintf (stage->line[1], sizeof stage->line[1], "%u books, %.1f kg: the middle hangs %.1f mm down, stress %.1f MPa; %.0f kg would break it", n, kg, 1000.0 * shelf.sag, shelf.stress / 1e6, shelf.bears);
	return stage->time < 16.5;
}

/* ==========================================================================
 * 5: what one person can push
 * ========================================================================== */

enum
{
	HEAD,
	TRUNK,
	HIP,
	ARM_L1,
	ARM_L2,
	ARM_R1,
	ARM_R2,
	LEG_L1,
	LEG_L2,
	LEG_R1,
	LEG_R2,
	FOOT_L,
	FOOT_R,
	HAND_L,
	HAND_R,
	NECK,
	N_LIMBS
};

static const struct
{
	const gchar *name;
	const gchar *made_of;
	gfloat       size[3];
	gfloat       color[4];
	gfloat       metallic;
	gdouble      inside;       /* kg */
	gfloat       hands;        /* m above the floor */
} pushed[3] = {
	{ "A cardboard box", "cardboard 4 mm", { 1.00f, 0.92f, 0.60f }, { 0.66f, 0.48f, 0.29f, 1 }, 0, 0.0, 0.85f },
	{ "A chest of drawers with clothes in it", "pine 20 mm", { 0.95f, 0.90f, 0.45f }, { 0.72f, 0.52f, 0.31f, 1 }, 0, 12.0, 0.78f },
	{ "A safe", "mild-steel 40 mm", { 0.60f, 0.85f, 0.60f }, { 0.20f, 0.24f, 0.25f, 1 }, 0.6f, 0.0, 0.80f }
};

#define TURN (6.5)

static void
push_begin (Stage *stage)
{
	const gfloat suit[4] = { 0.19f, 0.30f, 0.44f, 1 }, skin[4] = { 0.78f, 0.58f, 0.46f, 1 }, shirt[4] = { 0.76f, 0.34f, 0.20f, 1 }, shoe[4] = { 0.13f, 0.12f, 0.12f, 1 };
	guint        i;

	for (i = 0; i < 3; i++)
	{
		const gfloat at[3] = { 0.0f, pushed[i].size[1] / 2, i == 0 ? 0.0f : -30.0f };
		LrgEntity3D *thing = add_box (stage, pushed[i].name, at, pushed[i].size, pushed[i].color, 0.7f, pushed[i].metallic, pushed[i].made_of, i == 0 ? LRG_DYNAMICS_BODY_DYNAMIC : LRG_DYNAMICS_BODY_KINEMATIC);

		stage->things[i] = thing;
		if (pushed[i].inside > 0.0)
		{
			LrgMass clothes;

			lrg_mass_init_point (&clothes, pushed[i].inside, (const gdouble[3]) { 0, -0.1, 0 });
			lrg_weight_add_item (lrg_weight_component_get_weight (weight_of (thing)), "clothes", &clothes);
		}
	}
	for (i = 0; i < N_LIMBS; i++)
		stage->limbs[i] = add_shape (stage, i == HEAD || i == HAND_L || i == HAND_R ? LRG_PRIMITIVE_ICO_SPHERE : LRG_PRIMITIVE_CYLINDER,
		                             i == HEAD || i >= HAND_L ? skin : i == FOOT_L || i == FOOT_R ? shoe : i == TRUNK || (i >= ARM_L1 && i <= ARM_R2) ? shirt : suit, 0.8f);
	stage->man = lrg_pusher_new (lrg_world3d_get_physics (stage->world));
	stage->numbers[0] = -1.0;
}

/* a joint between @a and @b with bones of @l1 and @l2, bent towards @way (x, y) */
static void
bend (const gfloat *a,
      gfloat       *b,
      gfloat        l1,
      gfloat        l2,
      gfloat        way,
      gfloat       *joint)
{
	gfloat       d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	gfloat       length = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	const gfloat most = 0.999f * (l1 + l2);
	gfloat       along, off;
	guint        k;

	if (length > most)
	{
		for (k = 0; k < 3; k++)
			b[k] = a[k] + d[k] * most / length;
		for (k = 0; k < 3; k++)
			d[k] = b[k] - a[k];
		length = most;
	}
	along = (l1 * l1 - l2 * l2 + length * length) / (2 * length);
	off = sqrtf (MAX (l1 * l1 - along * along, 0.0f)) * way;
	joint[0] = a[0] + d[0] / length * along - d[1] / length * off;
	joint[1] = a[1] + d[1] / length * along + d[0] / length * off;
	joint[2] = a[2] + d[2] / length * along;
}

/* somebody of 1.75 m who leans by as much as they push: feet at @x, hands at @hx, @hy */
static void
pose_man (Stage  *stage,
          gfloat  x,
          gdouble walked,
          gfloat  lean,
          gfloat  hx,
          gfloat  hy)
{
	const gfloat hip[3] = { x + 0.88f * sinf (lean * 0.8f), 0.90f * cosf (lean * 0.8f), 0 };
	const gfloat neck[3] = { hip[0] + 0.52f * sinf (lean * 1.7f + 0.05f), hip[1] + 0.52f * cosf (lean * 1.7f + 0.05f), 0 };
	const gfloat head[3] = { neck[0] + 0.16f * sinf (lean + 0.05f), neck[1] + 0.16f * cosf (lean + 0.05f), 0 };
	guint        i;

	put_bar (stage->limbs[TRUNK], hip, neck, 0.13f);
	put_ball (stage->limbs[HEAD], head, 0.105f);
	put_bar (stage->limbs[NECK], neck, head, 0.05f);
	{
		const gfloat a[3] = { hip[0], hip[1] - 0.06f, 0 }, b[3] = { hip[0], hip[1] + 0.06f, 0 };

		put_bar (stage->limbs[HIP], a, b, 0.135f);
	}
	for (i = 0; i < 2; i++)
	{
		const gfloat  side = i == 0 ? 1.0f : -1.0f;
		const gdouble phase = walked / 1.25 + 0.5 * i;           /* steps of 62 cm */
		const gdouble part = phase - floor (phase);
		/* on the ground a foot stays, in the air it swings forward */
		const gfloat  forward = part < 0.6 ? 0.375f - (gfloat) (part * 1.25) : -0.375f + 0.75f * (gfloat) ((part - 0.6) / 0.4);
		const gfloat  lift = part < 0.6 ? 0.0f : 0.09f * (gfloat) sin (G_PI * (part - 0.6) / 0.4);
		const gfloat  shoulder[3] = { neck[0], neck[1] - 0.06f, side * 0.19f };
		const gfloat  thigh[3] = { hip[0], hip[1], side * 0.09f };
		gfloat        hand[3] = { hx, hy, side * 0.15f };
		gfloat        ankle[3] = { x + forward * 0.8f, 0.09f + lift, side * 0.10f };
		gfloat        elbow[3], knee[3];

		bend (shoulder, hand, 0.29f, 0.27f, -1.0f, elbow);
		put_bar (stage->limbs[i == 0 ? ARM_L1 : ARM_R1], shoulder, elbow, 0.048f);
		put_bar (stage->limbs[i == 0 ? ARM_L2 : ARM_R2], elbow, hand, 0.040f);
		put_ball (stage->limbs[i == 0 ? HAND_L : HAND_R], hand, 0.052f);
		bend (thigh, ankle, 0.44f, 0.43f, 1.0f, knee);
		put_bar (stage->limbs[i == 0 ? LEG_L1 : LEG_R1], thigh, knee, 0.075f);
		put_bar (stage->limbs[i == 0 ? LEG_L2 : LEG_R2], knee, ankle, 0.055f);
		{
			const gfloat heel[3] = { ankle[0] - 0.05f, ankle[1] - 0.05f, ankle[2] }, toe[3] = { ankle[0] + 0.17f, ankle[1] - 0.055f, ankle[2] };

			put_bar (stage->limbs[i == 0 ? FOOT_L : FOOT_R], heel, toe, 0.04f);
		}
	}
}

static gboolean
push_step (Stage *stage)
{
	const guint   which = MIN ((guint) (stage->time / TURN), 2u);
	const gdouble t = stage->time - which * TURN;
	const gdouble force = lrg_handling_get_push_force (0.6, FALSE, 75.0);
	LrgEntity3D  *thing = stage->things[which];
	const gfloat  push[3] = { 1, 0, 0 };
	const gfloat  walk[3] = { 1.1f, 0, 0 };
	const gfloat  half = pushed[which].size[0] / 2;
	gfloat        p[3];
	gfloat        from[3] = { 0.45f, 1.25f, 3.9f }, to[3] = { 0.35f, 0.72f, 0.0f };
	LrgHandling   takes;
	gdouble       now;

	if ((guint) stage->numbers[0] != which || stage->numbers[0] < 0.0)
	{
		guint i;

		/* the next one is brought in */
		lrg_pusher_release (stage->man);
		for (i = 0; i < 3; i++)
		{
			const gfloat at[3] = { 0.0f, pushed[i].size[1] / 2, i == which ? 0.0f : -30.0f };

			lrg_rigid_body_component_set_body_kind (body_of (stage->things[i]), i == which ? LRG_DYNAMICS_BODY_DYNAMIC : LRG_DYNAMICS_BODY_KINEMATIC);
			lrg_entity3d_set_position (stage->things[i], at);
		}
		stage->numbers[0] = which;
		stage->numbers[1] = -1.9;      /* where the feet are */
		stage->numbers[2] = 0.0;       /* walked */
		stage->numbers[3] = 0.0;       /* pushes with, as shown */
		stage->numbers[4] = 0.0;       /* leans */
		stage->numbers[5] = 0.0;
	}
	lrg_entity3d_get_world_position (thing, p);
	from[0] = to[0] = -0.35f + MAX (p[0], 0.0f);
	from[0] += 0.35f;
	look_from (stage, from, to);
	{
		/* how far in front of the feet the hands are, by how the body leans */
		const gdouble lean = stage->numbers[4];
		const gdouble drop = 0.90 * cos (0.8 * lean) + 0.46 * cos (1.7 * lean + 0.05) - pushed[which].hands;
		const gdouble reach = 0.88 * sin (0.8 * lean) + 0.46 * sin (1.7 * lean + 0.05) + sqrt (MAX (0.53 * 0.53 - drop * drop, 0.0));
		const gdouble gap = p[0] - half - reach - stage->numbers[1];
		gboolean      there;

		if (gap < 0.02)
			stage->numbers[5] = 1.0;       /* from now on the hands stay on it */
		there = stage->numbers[5] > 0.0;

		if (there)
		{
			const gfloat hands[3] = { p[0] - half, pushed[which].hands, 0 };

			lrg_pusher_push (stage->man, lrg_rigid_body_component_get_body_id (body_of (thing)), hands, walk, (gfloat) (force * CLAMP ((t - 1.0) / 0.8, 0.05, 1.0)));
			/* the feet follow the thing, and go back when the body leans more */
			now = stage->numbers[1] + CLAMP (gap, -0.03, 0.03);
			stage->numbers[2] += now - stage->numbers[1];
			stage->numbers[1] = now;
		}
		else
		{
			stage->numbers[1] += 1.1 * stage->numbers[14];
			stage->numbers[2] += 1.1 * stage->numbers[14];
		}
		stage->numbers[3] += ((there ? lrg_pusher_get_force (stage->man) : 0.0) - stage->numbers[3]) * 0.15;
		stage->numbers[4] += (0.16 + 0.20 * stage->numbers[3] / 200.0 - stage->numbers[4]) * 0.08;
		pose_man (stage, (gfloat) stage->numbers[1], stage->numbers[2], (gfloat) stage->numbers[4], (gfloat) (p[0] - half - 0.03 - (there ? 0.0 : MIN (gap, 0.35))),
		          pushed[which].hands + (there ? 0.0f : 0.25f * (gfloat) MIN (gap, 1.0)));
	}
	lrg_weight_component_get_handling (weight_of (thing), push, pushed[which].hands, -1.0, &takes);
	g_strlcpy (stage->line[0], pushed[which].name, sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "%.*f kg weigh %.0f N. One person pushes with %.0f N of the %.0f N they can%s", takes.weight < 100.0 ? 1 : 0, takes.weight / G, takes.weight,
	            stage->numbers[3], force, t < 1.6 ? "." : lrg_dynamics_world_get_mass (lrg_world3d_get_physics (stage->world), lrg_rigid_body_component_get_body_id (body_of (thing))) > 300.0f ?  ": it stays where it is." : ": it goes along.");
	return stage->time < 3 * TURN;
}

static const struct
{
	void     (*begin) (Stage *stage);
	gboolean (*step)  (Stage *stage);
} scenes[N_SCENES] = {
	{ cubes_begin, cubes_step }, { towel_begin, towel_step }, { seesaw_begin, seesaw_step }, { shelf_begin, shelf_step }, { push_begin, push_step }
};

/* ==========================================================================
 * Picture and sound
 * ========================================================================== */

/* a sound of the level, as it is at the camera: by its distance and no room */
static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          gpointer        user_data)
{
	Stage        *stage = user_data;
	guint         n = 0;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);
	gfloat        p[3];
	gdouble       far;
	guint         first;
	guint         i;

	(void) bus;
	lrg_air_pulse_get_position (pulse, p);
	far = MAX (sqrt (pow (p[0] - stage->eye[0], 2) + pow (p[1] - stage->eye[1], 2) + pow (p[2] - stage->eye[2], 2)), 0.3);
	first = (guint) MAX ((stage->time + far / 343.0) * RATE, 0.0);
	if (stage->sound->len < first + n)
		g_array_set_size (stage->sound, first + n);
	for (i = 0; i < n; i++)
		g_array_index (stage->sound, gfloat, first + i) += (gfloat) (samples[i] / far / FULL_SCALE);
}

static gboolean
scene_open (Stage *stage)
{
	g_autofree gchar *path = g_build_filename (stage->data, "weight", "room.rlevel", NULL);
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgLevel) level = NULL;

	g_clear_object (&stage->man);
	g_clear_object (&stage->world);
	stage->world = lrg_world3d_new ();
	level = lrg_level_load_world3d (path, stage->world, &error);
	if (level == NULL)
	{
		g_printerr ("weight: %s\n", error->message);
		return FALSE;
	}
	lrg_world3d_ensure_physics (stage->world);
	stage->frame = 0;
	stage->time = 0.0;
	memset (stage->numbers, 0, sizeof stage->numbers);
	for (guint i = 0; i < 8; i++)
	{
		stage->back[i] = -1.0;
		stage->fell[i] = 1e9;
	}
	stage->numbers[14] = 1.0 / 60.0;
	{
		LrgPhysicsSettings settings;

		lrg_dynamics_world_get_settings (lrg_world3d_get_physics (stage->world), &settings);
		stage->numbers[15] = settings.fixed_dt > 0.0f ? settings.fixed_dt : 1.0 / 60.0;
	}
	g_signal_connect (lrg_air_sound_bus_get (stage->world), "sound", G_CALLBACK (on_sound), stage);
	{
		const gfloat gap[4] = { 0.20f, 0.12f, 0.07f, 1 }, line[4] = { 0.70f, 0.71f, 0.69f, 1 };
		gint         i;

		/* the gaps between the floor boards and a rail on the wall, to see things move by */
		for (i = -40; i <= 40; i++)
		{
			const gfloat at[3] = { 0.34f * (gfloat) i, 0.0004f, 0 }, size[3] = { 0.004f, 0.001f, 8 };
			const gfloat post[3] = { 0.68f * (gfloat) i, 0.55f, -1.545f }, wide[3] = { 0.02f, 1.1f, 0.012f };

			add_box (stage, "Gap", at, size, gap, 0.9f, 0, NULL, 0);
			if (abs (i) <= 25)
				add_box (stage, "Panel", post, wide, line, 0.9f, 0, NULL, 0);
		}
		add_box (stage, "Rail", (const gfloat[3]) { 0, 1.1f, -1.54f }, (const gfloat[3]) { 40, 0.04f, 0.02f }, line, 0.9f, 0, NULL, 0);
	}
	scenes[stage->scene].begin (stage);
	return TRUE;
}

static void
write_line (Stage       *stage,
            const gchar *text,
            gfloat       x,
            gfloat       y,
            gboolean     large)
{
	const Font  font = large ? stage->font : stage->small;
	const Color white = { 255, 255, 255, 255 };
	const Color black = { 0, 0, 0, 170 };

	DrawTextEx (font, text, (Vector2) { x + 1.5f, y + 1.5f }, (float) font.baseSize, 0.0f, black);
	DrawTextEx (font, text, (Vector2) { x, y }, (float) font.baseSize, 0.0f, white);
}

/* words at a place of the world, in the middle over it */
static void
write_at (Stage        *stage,
          const gfloat *at,
          const gchar  *text,
          gfloat        down)
{
	LrgCamera           *camera = lrg_world3d_get_active_camera (stage->world);
	g_autoptr(GrlVector3) world = grl_vector3_new (at[0], at[1], at[2]);
	GrlVector2           screen = { 0, 0 };

	if (LRG_IS_CAMERA3D (camera) && lrg_camera3d_project_point (LRG_CAMERA3D (camera), world, WIDTH, HEIGHT, &screen, NULL))
	{
		const Vector2 size = MeasureTextEx (stage->small, text, (float) stage->small.baseSize, 0.0f);

		write_line (stage, text, screen.x - size.x / 2, screen.y - size.y + down, FALSE);
	}
}

static void
draw_words (Stage *stage)
{
	guint i;

	DrawRectangle (0, HEIGHT - 92, WIDTH, 92, (Color) { 18, 20, 24, 175 });
	write_line (stage, stage->line[0], 28, HEIGHT - 84, TRUE);
	write_line (stage, stage->line[1], 28, HEIGHT - 42, FALSE);
	{
		g_autofree gchar *gain = g_strdup_printf ("Sound: %.0f Pa at the camera are a full sample, in all scenes", FULL_SCALE);

		if (stage->time < 4.0)
			write_line (stage, gain, 28, 14, FALSE);
	}
	if (stage->scene == 0)
		for (i = 0; i < 8; i++)
		{
			const gdouble     kg = lrg_weight_component_get_mass (weight_of (stage->things[i]));
			g_autofree gchar *mass = g_strdup_printf (kg < 1.0 ? "%.2f kg" : "%.1f kg", kg);
			const gfloat      at[3] = { ((gfloat) i - 3.5f) * 0.30f, 1.12f, 0.0f };

			write_at (stage, at, cubes[i].name, -26);
			write_at (stage, at, mass, 0);
			if (stage->back[i] >= 0.0)
			{
				const gfloat      below[3] = { at[0], 0.0f, 0.12f };
				g_autofree gchar *up = g_strdup_printf ("up %.1f cm", 100.0 * stage->back[i]);

				write_at (stage, below, up, 34);
			}
		}
	else if (stage->scene == 1)
	{
		g_autofree gchar *shown = g_strdup_printf ("%.2f kg", fabs (stage->numbers[0]));
		const Vector2     size = MeasureTextEx (stage->font, shown, 54, 0);

		DrawRectangleRounded ((Rectangle) { WIDTH - 330, 60, 270, 96 }, 0.18f, 8, (Color) { 24, 34, 30, 235 });
		DrawTextEx (stage->font, shown, (Vector2) { WIDTH - 195 - size.x / 2, 80 }, 54, 0, (Color) { 150, 240, 170, 255 });
	}
}

static gboolean
stage_step (Stage       *stage,
            const gchar *picture,
            gdouble      moment)
{
	gboolean on;

	stage->time = ++stage->frame / 60.0;
	on = scenes[stage->scene].step (stage);
	lrg_world3d_step (stage->world, 1.0f / 60.0f);
	if (picture != NULL && stage->time < moment)
		return on;
	if (stage->target == NULL && WindowShouldClose ())
		return FALSE;
	BeginDrawing ();
	lrg_world3d_renderer_render (stage->renderer, stage->world, NULL, stage->target, stage->target != NULL ? WIDTH : 0, stage->target != NULL ? HEIGHT : 0);
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
		grl_render_texture_begin (stage->target);
	draw_words (stage);
	rlDrawRenderBatchActive ();
	if (stage->target != NULL)
	{
		Image shot;

		memset (&shot, 0, sizeof shot);
		shot.data = rlReadScreenPixels (WIDTH, HEIGHT);
		grl_render_texture_end (stage->target);
		shot.width = WIDTH;
		shot.height = HEIGHT;
		shot.mipmaps = 1;
		shot.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		if (stage->pipe != NULL)
			on = on && fwrite (shot.data, 4, WIDTH * HEIGHT, stage->pipe) == WIDTH * HEIGHT;
		if (picture != NULL)
		{
			ExportImage (shot, picture);
			on = FALSE;
		}
		UnloadImage (shot);
	}
	EndDrawing ();
	return on;
}

/* ==========================================================================
 * What it costs
 * ========================================================================== */

static void
bench (void)
{
	enum { N = 2000, STEPS = 600 };
	guint round;

	for (round = 0; round < 4; round++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_box (100, 0.5f, 100);
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
		g_autoptr(LrgLayers)        oak = lrg_layers_new_from_text ("oak", NULL);
		g_autoptr(GPtrArray)        links = g_ptr_array_new_with_free_func (g_object_unref);
		g_autoptr(GPtrArray)        weights = g_ptr_array_new_with_free_func (g_object_unref);
		const gfloat                g[3] = { 0, (gfloat) -G, 0 }, under[3] = { 0, -0.5f, 0 };
		guint                       ground, i, n;
		gint64                      made, stepped = 0, updated = 0, t;

		lrg_dynamics_world_set_gravity (world, g, NULL);
		lrg_dynamics_world_add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &ground, NULL);
		if (round >= 2)
			lrg_touches_set_body_layers (lrg_touches_get (world), ground, oak, 293.15, 0, 0);
		made = 0;
		for (i = 0; i < N; i++)
		{
			const gfloat at[3] = { (gfloat) (i % 50) * 0.6f - 15, 0.2f, (gfloat) (i / 50) * 0.6f - 12 };
			guint        body;

			lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 50, at, NULL, &body, NULL);
			lrg_dynamics_world_set_allow_sleep (world, body, FALSE, NULL);
			if (round == 0)
				continue;
			t = g_get_monotonic_time ();
			g_ptr_array_add (weights, lrg_weight_new_simple (box, "oak 20 mm", NULL));
			g_ptr_array_add (links, lrg_weight_link_new (g_ptr_array_index (weights, i), world, body));
			made += g_get_monotonic_time () - t;
			if (round >= 2)
				lrg_touches_set_body_layers (lrg_touches_get (world), body, oak, 293.15, 0, 0);
		}
		for (n = 0; n < STEPS; n++)
		{
			t = g_get_monotonic_time ();
			for (i = 0; i < links->len; i++)
			{
				if (round == 3)
					lrg_weight_set_water (g_ptr_array_index (weights, i), 0, 0.02 * n);
				lrg_weight_link_update (g_ptr_array_index (links, i), LRG_DYNAMICS_MASS_LEAVES, NULL);
			}
			updated += g_get_monotonic_time () - t;
			t = g_get_monotonic_time ();
			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			stepped += g_get_monotonic_time () - t;
		}
		{
			static const gchar *const what[4] = { "mass typed in", "made of layers, nothing changes", "the same, touching by materials", "the same, wetter every step" };

			g_print ("%-34s made %6.2f us, kept up %6.3f us, step %6.3f us a body\n", what[round], (gdouble) made / N, (gdouble) updated / N / STEPS, (gdouble) stepped / N / STEPS);
		}
	}
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
		g_autoptr(LrgPhysicsShape)  drum = lrg_physics_shape_new_cylinder (0.3f, 0.45f);
		LrgPhysicsShape            *shapes[2] = { box, drum };
		guint                       s;

		for (s = 0; s < 2; s++)
		{
			g_autoptr(LrgWeight)     weight = lrg_weight_new_simple (shapes[s], "mild-steel 2 mm", NULL);
			g_autoptr(LrgWeightLink) link = NULL;
			const gfloat             at[3] = { 0, 1, 0 }, spin[3] = { 0.5f, 0.2f, 1.0f };
			guint                    body, n;
			gint64                   t;

			lrg_weight_set_filling (weight, 0, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
			lrg_dynamics_world_add_body (world, shapes[s], LRG_DYNAMICS_BODY_DYNAMIC, 1, at, NULL, &body, NULL);
			link = lrg_weight_link_new (weight, world, body);
			lrg_dynamics_world_set_angular_velocity (world, body, spin, NULL);
			t = g_get_monotonic_time ();
			for (n = 0; n < 6000; n++)
				lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			g_print ("half a %s of water that swings: %.2f us a step\n", s == 0 ? "box" : "drum", (gdouble) (g_get_monotonic_time () - t) / 6000.0);
			lrg_dynamics_world_remove_body (world, body, NULL);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	gint                      scene = 0;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *data = NULL;
	gchar                   **picture = NULL;
	gboolean                  timed = FALSE;
	const GOptionEntry        entries[] = {
		{ "scene", 's', 0, G_OPTION_ARG_INT, &scene, "1 cubes, 2 towel, 3 seesaw, 4 shelf, 5 pushing; 0 all", "N" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film, and its sound beside it", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_NONE, &timed, "One moment: then SECONDS FILE", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Folder of the examples' data", "DIR" },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, NULL, "What it costs", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &picture, NULL, NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new (NULL);
	g_autoptr(GError)         error = NULL;
	Stage                     stage;
	guint                     first, last;
	gint                      i;

	for (i = 1; i < argc; i++)
		if (g_str_equal (argv[i], "--bench"))
		{
			bench ();
			return 0;
		}
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("weight: %s\n", error->message);
		return 2;
	}
	if (timed && (picture == NULL || g_strv_length (picture) != 2))
	{
		g_printerr ("weight: --picture SECONDS FILE\n");
		return 2;
	}
	memset (&stage, 0, sizeof stage);
	stage.data = data != NULL ? data : "examples/data";
	stage.sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	SetTraceLogLevel (LOG_WARNING);
	if (film != NULL || timed)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage.window = grl_window_new (WIDTH, HEIGHT, "Weight");
	if (!IsWindowReady () || !lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("weight: no window\n");
		return 1;
	}
	{
		const gchar *const files[] = { "/usr/share/fonts/open-sans/OpenSans-Bold.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf", NULL };

		stage.font = stage.small = GetFontDefault ();
		for (i = 0; files[i] != NULL; i++)
			if (g_file_test (files[i], G_FILE_TEST_EXISTS))
			{
				stage.font = LoadFontEx (files[i], 34, NULL, 0);
				stage.small = LoadFontEx (files[i], 21, NULL, 0);
				SetTextureFilter (stage.font.texture, TEXTURE_FILTER_BILINEAR);
				break;
			}
	}
	stage.renderer = lrg_world3d_renderer_new ();
	if (film != NULL || timed)
		stage.target = grl_render_texture_new (WIDTH, HEIGHT);
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (film);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -c:v libx264 -crf 19 -pix_fmt yuv420p %s", WIDTH, HEIGHT, quoted);

		stage.pipe = popen (command, "w");
	}
	first = scene >= 1 && scene <= (gint) N_SCENES ? (guint) scene - 1u : 0u;
	last = scene >= 1 && scene <= (gint) N_SCENES ? first : N_SCENES - 1u;
	for (stage.scene = first; stage.scene <= last; stage.scene++)
	{
		if (!scene_open (&stage))
			return 1;
		while (stage_step (&stage, timed ? picture[1] : NULL, timed ? g_ascii_strtod (picture[0], NULL) : 0.0))
			;
		if (stage.target == NULL && WindowShouldClose ())
			break;
	}
	if (stage.pipe != NULL)
	{
		g_autofree gchar       *path = g_strconcat (film, ".wav", NULL);
		g_autoptr(LrgWaveData)  wave = NULL;
		guint                   n;

		pclose (stage.pipe);
		g_array_set_size (stage.sound, MAX ((guint) (stage.time * RATE), 1u));
		for (n = 0; n < stage.sound->len; n++)
			stage.loudest = MAX (stage.loudest, fabs (g_array_index (stage.sound, gfloat, n)));
		wave = lrg_wave_data_new_from_samples (RATE, 32, 1, (const guint8 *) stage.sound->data, (gsize) stage.sound->len * sizeof (gfloat));
		if (wave == NULL || !lrg_wave_data_export_wav (wave, path, &error))
			g_printerr ("weight: no sound\n");
		g_print ("sound: %.0f Pa are a full sample; the loudest is %.2f\n", FULL_SCALE, stage.loudest);
	}
	g_clear_object (&stage.man);
	g_clear_pointer (&stage.been, lrg_condition_free);
	g_clear_object (&stage.kinds);
	g_clear_object (&stage.world);
	g_array_unref (stage.sound);
	lrg_world3d_renderer_release (stage.renderer);
	g_clear_object (&stage.renderer);
	g_clear_object (&stage.target);
	g_strfreev (picture);
	return 0;
}
