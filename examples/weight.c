/* weight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things weigh what they are made of: the same cube in eight materials on boards that
 * give, a towel on a line that is soaked and wrung, a feather, a brick and a block of iron
 * on pillows, a seesaw, balls on wood and tile, a shelf that is filled until it breaks,
 * and what one person can push over.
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

static const gchar *license_text =
	"weight - things weigh what they are made of\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define WIDTH  (1280)
#define HEIGHT (720)
#define RATE   (48000u)
#define G      (9.80665)
#define N_SCENES (7u)
/* the one gain of all sound: this many pascal at the camera are a full sample */
#define FULL_SCALE (200.0)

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

/* ==========================================================================
 * Surfaces that change
 * ========================================================================== */

/* a net of @across by @along points; NaN-free heights and places come from outside */
static void
show_net (LrgEntity3D  *entity,
          const gfloat *p,
          guint         across,
          guint         along)
{
	g_autofree gfloat     *normals = g_new0 (gfloat, 3u * across * along);
	g_autoptr(GArray)      faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(LrgMeshData) mesh = NULL;
	guint                  i, k, r, c;

	for (r = 0; r < along; r++)
		for (c = 0; c < across; c++)
		{
			const guint   at = r * across + c;
			const gfloat *left = p + 3u * (r * across + (c > 0 ? c - 1u : c)), *right = p + 3u * (r * across + MIN (c + 1u, across - 1u));
			const gfloat *up = p + 3u * ((r > 0 ? r - 1u : r) * across + c), *low = p + 3u * (MIN (r + 1u, along - 1u) * across + c);
			gfloat        u[3], v[3], n[3], size = 0.0f;

			for (k = 0; k < 3; k++)
			{
				u[k] = right[k] - left[k];
				v[k] = low[k] - up[k];
			}
			for (k = 0; k < 3; k++)
			{
				n[k] = v[(k + 1) % 3] * u[(k + 2) % 3] - v[(k + 2) % 3] * u[(k + 1) % 3];
				size += n[k] * n[k];
			}
			for (k = 0; k < 3; k++)
				normals[3u * at + k] = size > 0.0f ? n[k] / sqrtf (size) : k == 1 ? 1.0f : 0.0f;
			if (r + 1u < along && c + 1u < across)
			{
				const guint32 six[6] = { at, at + across, at + 1u, at + 1u, at + across, at + across + 1u };

				g_array_append_vals (faces, six, 6);
			}
		}
	mesh = lrg_mesh_data_new_from_triangles (p, 3u * across * along, (const guint32 *) (gpointer) faces->data, faces->len, NULL);
	i = 3u * across * along;
	if (mesh == NULL)
		return;
	lrg_mesh_data_set_normals (mesh, normals, i);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
}

static LrgEntity3D *
add_net (Stage        *stage,
         const gfloat *color,
         gfloat        roughness)
{
	LrgEntity3D *entity = add_shape (stage, LRG_PRIMITIVE_CUBE, color, roughness);

	g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT), "double-sided", TRUE, NULL);
	return entity;
}

/* ==========================================================================
 * 1: eight cubes on boards that give
 * ========================================================================== */

static const struct
{
	const gchar *of;
	const gchar *name;
	gfloat       color[4];
	gfloat       roughness;
	gfloat       metallic;
	gfloat       turned[3];      /* degrees: nobody lets go of a cube quite level */
} cubes[8] = {
	{ "balsa", "Balsa", { 0.80f, 0.66f, 0.45f, 1 }, 0.8f, 0, { 14, 25, 9 } },
	{ "oak", "Oak", { 0.45f, 0.27f, 0.13f, 1 }, 0.6f, 0, { -9, 12, 16 } },
	{ "ice", "Ice, -10 C", { 0.70f, 0.85f, 0.93f, 1 }, 0.12f, 0, { 8, 40, -13 } },
	{ "concrete", "Concrete", { 0.50f, 0.50f, 0.48f, 1 }, 0.95f, 0, { 17, -20, 6 } },
	{ "aluminium", "Aluminium", { 0.80f, 0.82f, 0.85f, 1 }, 0.35f, 0.6f, { -12, 33, -8 } },
	{ "mild-steel", "Steel", { 0.46f, 0.50f, 0.56f, 1 }, 0.35f, 0.7f, { 10, 15, 12 } },
	{ "lead", "Lead", { 0.20f, 0.21f, 0.25f, 1 }, 0.65f, 0.3f, { -7, 28, 15 } },
	{ "gold", "Gold", { 1.00f, 0.72f, 0.20f, 1 }, 0.25f, 0.9f, { 11, 20, -9 } }
};

#define CUBE      (0.12f)
#define STATION   (0.46f)       /* from one to the next */
#define BOARD_W   (0.42f)       /* boards nailed together, on two beams */
#define BOARD_L   (0.90f)
#define BOARD_H   (0.028f)
#define DECK      (0.16f)       /* its top above the floor */
#define FALL      (0.90f)
#define NET_X     (85u)
#define NET_Z     (121u)
#define N_PEGS    (4u)
#define EVERY     (1.9)

typedef struct
{
	LrgEntity3D *board;
	LrgEntity3D *seen;           /* its top: bends and keeps its dents */
	LrgEntity3D *cube;
	LrgEntity3D *glass;
	LrgEntity3D *water;
	LrgEntity3D *pegs[N_PEGS];
	gfloat      *dents;          /* m, by point of the net */
	gdouble      down;           /* m the middle of the board hangs down */
	gdouble      speed;
	gdouble      heavier;        /* kg that swing with it */
	gdouble      dent;           /* deepest */
	gdouble      back;           /* speed after by speed before */
	gboolean     struck;
	gboolean     moved;
} Station;

static Station stations[8];

static gdouble
drop_time (guint i)
{
	return 1.0 + EVERY * i;
}

static gfloat
station_x (guint i)
{
	return ((gfloat) i - 3.5f) * STATION;
}

/* a board on two beams, struck in its middle */
static gdouble
board_spring (void)
{
	LrgSubstance *oak = lrg_substance_library_get (lrg_substance_library_get_default (), "oak", NULL);

	return 48.0 * lrg_substance_ask (oak, "stiffness", 293.15, 0, 0) * BOARD_W * pow (BOARD_H, 3) / 12.0 / pow (BOARD_L, 3);
}

/* how high above its lowest corner the underside of the cube is at (@x, @z); far away
 * where there is no cube above */
static gdouble
underside (LrgEntity3D *cube,
           gdouble      x,
           gdouble      z)
{
	gfloat  m[16], p[3], q[4];
	gdouble low = -1e9, high = 1e9;
	guint   k;
	const gfloat one[3] = { 1, 1, 1 };

	lrg_entity3d_get_position (cube, p);
	lrg_entity3d_get_rotation (cube, q);
	lrg_math3d_compose_quat (p, q, one, m);
	/* the line upwards through (x, z) against the three pairs of faces */
	for (k = 0; k < 3; k++)
	{
		const gdouble along = m[4 * k + 1];
		const gdouble from = (x - p[0]) * m[4 * k] + (0.0 - p[1]) * m[4 * k + 1] + (z - p[2]) * m[4 * k + 2];

		if (fabs (along) < 1e-6)
		{
			if (fabs (from) > CUBE / 2)
				return 1e9;
			continue;
		}
		low = MAX (low, MIN ((-CUBE / 2 - from) / along, (CUBE / 2 - from) / along));
		high = MIN (high, MAX ((-CUBE / 2 - from) / along, (CUBE / 2 - from) / along));
	}
	return low <= high ? low : 1e9;
}

/* what does not come back of the blow presses wood away: energy by hardness is a volume,
 * and the dent has the shape of what made it */
static void
make_dent (Station *s,
           guint    i,
           gdouble  mass,
           gdouble  speed)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	const gdouble        oak = lrg_substance_ask (lrg_substance_library_get (library, "oak", NULL), "hardness", 293.15, 0, 0) * 1.38;
	const gdouble        own = lrg_substance_ask (lrg_substance_library_get (library, cubes[i].of, NULL), "hardness", 263.15, 0, 0);
	/* the blow is over before the board has moved: it is one of the cube against the part
	 * of the board that swings.  The softer of the two takes more of it */
	const gdouble        board = 17.0 / 35.0 * lrg_weight_component_get_mass (weight_of (s->board));
	const gdouble        volume = 0.5 * mass * board / (mass + board) * speed * speed * (1.0 - s->back * s->back) / oak * (own > 0.0 && isfinite (own) ? own / (own + oak) : 0.5);
	const gdouble        cell = (gdouble) BOARD_W / (NET_X - 1u) * BOARD_L / (NET_Z - 1u);
	g_autofree gdouble  *clear = g_new (gdouble, NET_X * NET_Z);
	gdouble              lowest = 1e9, from = 0.0, to = 0.05;
	guint                n, r, c;

	for (r = 0; r < NET_Z; r++)
		for (c = 0; c < NET_X; c++)
		{
			clear[r * NET_X + c] = underside (s->cube, station_x (i) + ((gdouble) c / (NET_X - 1u) - 0.5) * BOARD_W, ((gdouble) r / (NET_Z - 1u) - 0.5) * BOARD_L);
			lowest = MIN (lowest, clear[r * NET_X + c]);
		}
	for (n = 0; n < 40; n++)
	{
		const gdouble deep = 0.5 * (from + to);
		gdouble       sum = 0.0;

		for (r = 0; r < NET_X * NET_Z; r++)
			sum += MAX (deep - (clear[r] - lowest), 0.0) * cell;
		if (sum < volume)
			from = deep;
		else
			to = deep;
	}
	for (r = 0; r < NET_X * NET_Z; r++)
	{
		const gdouble in = from - (clear[r] - lowest);

		if (in > 0.0)
			s->dents[r] = MAX (s->dents[r], (gfloat) in);
	}
	s->dent = MAX (s->dent, from);
	s->moved = TRUE;
}

static void
show_board (Station *s,
            guint    i)
{
	g_autofree gfloat *p = g_new (gfloat, 3u * NET_X * NET_Z);
	guint              r, c;

	for (r = 0; r < NET_Z; r++)
		for (c = 0; c < NET_X; c++)
		{
			const gdouble z = (gdouble) r / (NET_Z - 1u);
			gfloat       *at = p + 3u * (r * NET_X + c);

			at[0] = station_x (i) + ((gfloat) c / (NET_X - 1u) - 0.5f) * BOARD_W;
			at[1] = DECK + 0.0005f - (gfloat) (s->down * sin (G_PI * z)) - s->dents[r * NET_X + c];
			at[2] = ((gfloat) z - 0.5f) * BOARD_L;
		}
	show_net (s->seen, p, NET_X, NET_Z);
	s->moved = FALSE;
}

/* the water in a glass as it stands: a cylinder with a surface that leans */
static void
show_water (LrgEntity3D *water,
            LrgEntity3D *glass,
            gfloat       radius,
            gfloat       half)
{
	LrgWeightComponent *weight = weight_of (glass);
	LrgWeightLink      *link = lrg_weight_component_get_link (weight);
	LrgFilling         *filling = link != NULL && lrg_weight_link_get_n_fillings (link) > 0 ? lrg_weight_link_get_filling (link, 0) : NULL;
	const gfloat        level = 2.0f * half * (gfloat) lrg_weight_get_level (lrg_weight_component_get_weight (weight), 0);
	gfloat              c[3] = { 0, 0, 0 }, p[3], q[4], net[3 * 25 * 4];
	guint               i;

	if (filling != NULL)
		lrg_filling_get_center (filling, c);
	for (i = 0; i < 25; i++)
	{
		const gdouble a = 2.0 * G_PI * i / 24.0;
		const gfloat  x = radius * (gfloat) cos (a), z = radius * (gfloat) sin (a);
		/* its balance point is off by r^2 / 4 h of the slope */
		const gfloat  top = CLAMP (-half + level + (x * c[0] + z * c[2]) * 4.0f * level / (radius * radius), -half + 0.2f * level, half);
		const gfloat  middle = -half + level;
		const gfloat  rows[4][3] = { { 0, middle, 0 }, { x, top, z }, { x, -half, z }, { 0, -half, 0 } };

		memcpy (net + 3 * i, rows[0], sizeof rows[0]);
		memcpy (net + 3 * (25 + i), rows[1], sizeof rows[0]);
		memcpy (net + 3 * (50 + i), rows[2], sizeof rows[0]);
		memcpy (net + 3 * (75 + i), rows[3], sizeof rows[0]);
	}
	show_net (water, net, 25, 4);
	lrg_entity3d_get_position (glass, p);
	lrg_entity3d_get_rotation (glass, q);
	lrg_entity3d_set_position (water, p);
	lrg_entity3d_set_rotation (water, q);
}

#define GLASS_R (0.032f)
#define GLASS_H (0.050f)        /* half */

/* a round thing that weighs: a glass, a peg, a ball's stand */
static LrgEntity3D *
add_round (Stage        *stage,
           const gfloat *at,
           gfloat        radius,
           gfloat        half,
           const gfloat *color,
           gfloat        roughness,
           const gchar  *made_of)
{
	LrgEntity3D                      *entity = add_shape (stage, LRG_PRIMITIVE_CYLINDER, color, roughness);
	g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_CYLINDER, "radius", radius, "half-height", half, NULL);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new (made_of);

	g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT), "radius", radius, "height", 2.0f * half, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	lrg_entity3d_set_position (entity, at);
	return entity;
}

static void
cubes_begin (Stage *stage)
{
	const gfloat size[3] = { CUBE, CUBE, CUBE };
	const gfloat wood[4] = { 0.56f, 0.38f, 0.22f, 1 }, beam[4] = { 0.36f, 0.25f, 0.15f, 1 }, match[4] = { 0.88f, 0.76f, 0.55f, 1 };
	const gfloat glass[4] = { 0.80f, 0.90f, 0.92f, 0.28f }, water[4] = { 0.35f, 0.60f, 0.78f, 0.75f };
	const gfloat x_axis[3] = { 1, 0, 0 }, y_axis[3] = { 0, 1, 0 }, z_axis[3] = { 0, 0, 1 };
	guint        i, k;

	/* a board swings some thirty times a second: small steps */
	lrg_world3d_set_fixed_step (stage->world, 1.0f / 240.0f);
	stage->numbers[15] = 1.0 / 240.0;
	for (i = 0; i < 2; i++)
	{
		const gfloat at[3] = { 0, (DECK - BOARD_H) / 2, (i == 0 ? -0.5f : 0.5f) * (BOARD_L - 0.05f) }, long_one[3] = { 8 * STATION, DECK - BOARD_H, 0.05f };

		add_box (stage, "Beam", at, long_one, beam, 0.8f, 0, NULL, 0);
	}
	for (i = 0; i < 8; i++)
	{
		Station     *s = &stations[i];
		const gfloat plank[3] = { BOARD_W, BOARD_H, BOARD_L }, plank_at[3] = { station_x (i), DECK - BOARD_H / 2, 0 };
		const gfloat at[3] = { station_x (i), DECK + FALL + CUBE / 2, -0.03f };
		const gfloat glass_at[3] = { station_x (i) + 0.135f, DECK + GLASS_H, 0.17f };
		gfloat       a[4], b[4], c[4], q[4];

		g_free (s->dents);
		memset (s, 0, sizeof *s);
		s->dents = g_new0 (gfloat, NET_X * NET_Z);
		s->board = add_box (stage, "Boards", plank_at, plank, wood, 0.6f, 0, "oak", LRG_DYNAMICS_BODY_KINEMATIC);
		s->seen = add_net (stage, wood, 0.6f);
		s->cube = stage->things[i] = add_box (stage, cubes[i].of, at, size, cubes[i].color, cubes[i].roughness, cubes[i].metallic, cubes[i].of, LRG_DYNAMICS_BODY_KINEMATIC);
		g_object_set (body_of (s->cube), "ccd", TRUE, NULL);
		lrg_math3d_quat_from_axis_angle (x_axis, cubes[i].turned[0] * (gfloat) G_PI / 180.0f, a);
		lrg_math3d_quat_from_axis_angle (y_axis, cubes[i].turned[1] * (gfloat) G_PI / 180.0f, b);
		lrg_math3d_quat_from_axis_angle (z_axis, cubes[i].turned[2] * (gfloat) G_PI / 180.0f, c);
		lrg_math3d_quat_multiply (b, a, q);
		lrg_math3d_quat_multiply (c, q, a);
		lrg_entity3d_set_rotation (s->cube, a);
		if (g_str_equal (cubes[i].of, "ice"))
			g_object_set (weight_of (s->cube), "temperature", 263.15, NULL);
		s->glass = add_round (stage, glass_at, GLASS_R, GLASS_H, glass, 0.05f, "window-glass 2 mm");
		g_object_set (weight_of (s->glass), "filling", "water", "filling-level", 0.68, NULL);
		s->water = add_net (stage, water, 0.05f);
		for (k = 0; k < N_PEGS; k++)
		{
			/* two stand, two lie across each other */
			const gfloat stands[3] = { station_x (i) - 0.15f + 0.05f * (gfloat) k, DECK + 0.035f, 0.21f };
			const gfloat lies[3] = { station_x (i) - 0.15f + 0.012f * (gfloat) k, DECK + 0.004f + 0.008f * (gfloat) (k - 2u), 0.29f };
			const gfloat upright[3] = { 0.009f, 0.070f, 0.009f }, along[3] = { 0.070f, 0.008f, 0.008f };

			s->pegs[k] = add_box (stage, "Stick", k < 2 ? stands : lies, k < 2 ? upright : along, match, 0.8f, 0, "pine", LRG_DYNAMICS_BODY_DYNAMIC);
			if (k == 3)
			{
				lrg_math3d_quat_from_axis_angle (y_axis, 1.1f, q);
				lrg_entity3d_set_rotation (s->pegs[k], q);
			}
		}
		show_board (s, i);
	}
}

/* the boards of one station: struck they swing with the thing on them, and all that
 * stands there goes with them */
static void
swing_board (Stage   *stage,
             Station *s,
             guint    i)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (stage->world);
	const guint       cube = lrg_rigid_body_component_get_body_id (body_of (s->cube));
	const gdouble     spring = board_spring ();
	/* 17/35 of a beam swings with its middle (Rayleigh) */
	const gdouble     board = 17.0 / 35.0 * lrg_weight_component_get_mass (weight_of (s->board));
	const gfloat      rest[3] = { station_x (i), DECK - BOARD_H / 2, 0 };
	gfloat            p[3];
	gfloat            v[3];
	gdouble           mass, w, dt = stage->numbers[15], before = s->down;

	if (lrg_rigid_body_component_get_body_kind (body_of (s->cube)) != LRG_DYNAMICS_BODY_DYNAMIC)
		return;
	mass = lrg_dynamics_world_get_mass (physics, cube);
	lrg_dynamics_world_get_linear_velocity (physics, cube, v, NULL);
	/* its fall ends: what it had goes into both */
	if (stage->fell[i] < -0.6 && v[1] > stage->fell[i] + 0.5)
	{
		const gdouble speed = -stage->fell[i];

		s->back = CLAMP (v[1] / speed, 0.0, 1.0);

		make_dent (s, i, mass, speed);
		s->heavier = mass;
		s->speed += (v[1] - stage->fell[i]) * mass / (board + mass);
		s->struck = TRUE;
	}
	stage->fell[i] = v[1];
	if (!s->struck)
		return;
	w = sqrt (spring / (board + s->heavier));
	s->speed = (s->speed - dt * w * w * (s->down - mass * G / spring)) / (1.0 + 2.0 * 0.07 * w * dt);
	s->down += dt * s->speed;
	if (fabs (s->down - before) > 1e-6)
	{
		memcpy (p, rest, sizeof p);
		p[1] -= (gfloat) (0.85 * s->down);
		lrg_entity3d_set_position (s->board, p);
		s->moved = TRUE;
	}
}

static gboolean
cubes_step (Stage *stage)
{
	const gdouble end = drop_time (7) + 2.4;
	/* along the row with those that fall, then back to see all */
	const gdouble far = CLAMP ((stage->time - end) / 1.6, 0.0, 1.0);
	const gdouble all = far * far * (3 - 2 * far);
	const gdouble at = CLAMP ((stage->time - drop_time (0) + 0.9) / EVERY - 0.45, 0.35, 6.65);
	const gfloat  x = (gfloat) ((1.0 - all) * ((at - 3.5) * STATION));
	const gfloat  from[3] = { x, 0.72f + 0.22f * (gfloat) all, 1.50f + 1.75f * (gfloat) all }, to[3] = { x, 0.20f, 0.0f };
	guint         i;

	look_from (stage, from, to);
	for (i = 0; i < 8; i++)
	{
		if (stage->time >= drop_time (i) && lrg_rigid_body_component_get_body_kind (body_of (stage->things[i])) == LRG_DYNAMICS_BODY_KINEMATIC)
			lrg_rigid_body_component_set_body_kind (body_of (stage->things[i]), LRG_DYNAMICS_BODY_DYNAMIC);
		if (stations[i].moved)
			show_board (&stations[i], i);
		show_water (stations[i].water, stations[i].glass, GLASS_R - 0.002f, GLASS_H - 0.002f);
	}
	g_strlcpy (stage->line[0], "The same cube of 12 cm, in eight materials", sizeof stage->line[0]);
	g_strlcpy (stage->line[1], "Nobody typed in a mass. Each falls 0.9 m onto 28 mm of oak on two beams: the boards give by their stiffness, and dent by their hardness.", sizeof stage->line[1]);
	return stage->time < end + 4.0;
}

/* the boards swing in the small steps of the world, between two pictures */
static void
cubes_small (Stage *stage)
{
	guint i;

	for (i = 0; i < 8; i++)
		swing_board (stage, &stations[i], i);
}

/* ==========================================================================
 * 2: a towel on a line
 * ========================================================================== */

#define TOWEL_W  (0.70f)
#define TOWEL_L  (1.15f)
#define TOWEL_C  (29u)
#define TOWEL_R  (47u)
#define BANDS    (12u)
#define N_DROPS  (90u)
#define LINE_Y   (1.62f)
/* kg of water by kg of cloth that stay in it when it hangs */
#define HOLDS    (2.2)

enum
{
	TOWEL = 0,
	STREAM_T = 1,
	LINE_A = 2,
	LINE_B = 6,
	PEG = 7,
	HANDS = 10,
	BAND = 12
};

static struct
{
	gdouble wet[BANDS];
	gdouble out;                 /* kg that has yet to leave as drops */
	gdouble hangs;               /* m the line sags */
	gfloat  drops[N_DROPS][6];
	guint   next;
	LrgEntity3D *seen[N_DROPS];
} towel;

static void
towel_begin (Stage *stage)
{
	const gfloat cloth[4] = { 0.80f, 0.50f, 0.36f, 1 }, water[4] = { 0.45f, 0.68f, 0.85f, 1 }, rope[4] = { 0.86f, 0.84f, 0.78f, 1 };
	const gfloat peg[4] = { 0.72f, 0.55f, 0.34f, 1 }, skin[4] = { 0.78f, 0.58f, 0.46f, 1 };
	const gfloat at[3] = { -TOWEL_W / 2, LINE_Y, 0.0f };
	g_autoptr(LrgClothComponent)  hung = lrg_cloth_component_new ();
	g_autoptr(LrgWeightComponent) weight = lrg_weight_component_new ("towelling 2.3 mm");
	LrgEntity3D                  *entity = lrg_entity3d_new ();
	guint                         i;

	memset (&towel, 0, sizeof towel);
	lrg_entity3d_set_name (entity, "Towel");
	lrg_cloth_component_set_grid (hung, TOWEL_C, TOWEL_R, TOWEL_W, TOWEL_L);
	lrg_cloth_component_set_pin_edges (hung, LRG_CLOTH_PIN_NONE);
	/* we draw it ourselves, to see how far the water has come */
	g_object_set (hung, "color-a", 0.0f, "cast-shadows", FALSE, "bend-compliance", 0.00002f, "damping", 0.6f, "drag", 1.1f, "thickness", 0.006f, "substeps", 6u, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (hung));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (stage->world, entity);
	g_object_unref (entity);
	stage->things[TOWEL] = entity;
	stage->things[STREAM_T] = add_shape (stage, LRG_PRIMITIVE_CYLINDER, water, 0.1f);
	for (i = 0; i < 5; i++)
		stage->things[LINE_A + i] = add_shape (stage, LRG_PRIMITIVE_CYLINDER, rope, 0.9f);
	for (i = 0; i < 3; i++)
		stage->things[PEG + i] = add_box (stage, "Peg", at, (const gfloat[3]) { 0.012f, 0.07f, 0.018f }, peg, 0.8f, 0, NULL, 0);
	for (i = 0; i < 2; i++)
		stage->things[HANDS + i] = add_shape (stage, LRG_PRIMITIVE_ICO_SPHERE, skin, 0.7f);
	for (i = 0; i < BANDS; i++)
		stage->things[BAND + i] = add_net (stage, cloth, 0.95f);
	for (i = 0; i < N_DROPS; i++)
	{
		towel.seen[i] = add_shape (stage, LRG_PRIMITIVE_ICO_SPHERE, water, 0.05f);
		towel.drops[i][1] = -9.0f;
	}
}

static void
let_drop (gfloat x,
          gfloat y,
          gfloat z)
{
	gfloat *d = towel.drops[towel.next++ % N_DROPS];

	d[0] = x + (gfloat) g_random_double_range (-0.004, 0.004);
	d[1] = y;
	d[2] = z + (gfloat) g_random_double_range (-0.004, 0.004);
	d[3] = d[4] = d[5] = 0.0f;
}

static gdouble
ease (gdouble t,
      gdouble from,
      gdouble to)
{
	const gdouble s = CLAMP ((t - from) / (to - from), 0.0, 1.0);

	return s * s * (3.0 - 2.0 * s);
}

static gboolean
towel_step (Stage *stage)
{
	static const guint pegs[3] = { 1, TOWEL_C / 2, TOWEL_C - 2 };
	const gdouble t = stage->time, dt = 1.0 / 60.0;
	const gfloat  from[3] = { 0.55f, 1.12f, 2.35f }, to[3] = { 0.06f, 1.02f, 0.0f }, far_down[3] = { 0, -9, 0 };
	LrgEntity3D  *entity = stage->things[TOWEL];
	LrgCloth     *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT)));
	const gdouble dry = 0.506 * TOWEL_W * TOWEL_L, part = dry / BANDS;
	/* taken in both hands: gathered, turned, held, turned back, hung up again */
	const gdouble gather = ease (t, 13.0, 14.2) * (1.0 - ease (t, 19.0, 20.2));
	const gdouble turn = 3.3 * 2.0 * G_PI * ease (t, 14.2, 16.6) * (1.0 - ease (t, 17.7, 19.2));
	const gfloat *p;
	gdouble       wet = 0.0, kg;
	guint         i, k, n = 0;

	look_from (stage, from, to);
	/* a jug is poured along its upper edge: 1.1 kg in six seconds */
	if (t > 4.0 && t < 10.0)
	{
		const gfloat x = (gfloat) (0.27 * sin ((t - 4.0) * 1.6));
		const gfloat a[3] = { x, 2.4f, 0.004f }, b[3] = { x, LINE_Y - (gfloat) towel.hangs - 0.01f, 0.004f };

		towel.wet[0] += 1.25 / 6.0 * dt / part;
		put_bar (stage->things[STREAM_T], a, b, 0.0045f);
	}
	else
		lrg_entity3d_set_position (stage->things[STREAM_T], far_down);
	/* what a part cannot hold runs down to the next; at the lower edge it drips */
	for (i = 0; i < BANDS; i++)
	{
		const gdouble holds = HOLDS - 1.35 * ease (turn, 4.0, 19.0);
		const gdouble over = MAX (towel.wet[i] - holds, 0.0) * MIN (dt * (turn > 1.0 ? 2.5 : 5.0), 1.0);

		towel.wet[i] -= over;
		if (turn > 1.0)
			towel.out += over * part;
		else if (i + 1u < BANDS)
			towel.wet[i + 1u] += over;
		else
			towel.out += over * part;
	}
	/* and dry cloth draws it on, slowly */
	for (i = 0; i + 1u < BANDS; i++)
	{
		const gdouble by = (towel.wet[i] - towel.wet[i + 1u]) * dt * 0.05;

		towel.wet[i] -= by;
		towel.wet[i + 1u] += by;
	}
	for (i = 0; i < BANDS; i++)
		wet += towel.wet[i] / BANDS;
	g_object_set (weight_of (entity), "wetness", wet, NULL);
	kg = lrg_weight_component_get_mass (weight_of (entity));
	/* a line drawn tight with 70 N between hooks two metres apart: it sags by the load */
	towel.hangs += (kg * G * 2.0 / (4.0 * 70.0) - towel.hangs) * 0.05;
	/* a light wind that comes and goes */
	lrg_cloth_component_set_wind (LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT)), 0.3f, 0.0f,
	                              (gfloat) (1.7 * (0.55 + 0.45 * sin (t * 1.9)) * (1.0 - gather)));
	for (i = 0; i < TOWEL_C; i++)
	{
		const gdouble across = (gdouble) i / (TOWEL_C - 1u) - 0.5;
		const gdouble fold = across * 5.0 * 2.0 * G_PI;
		gboolean      peg = i == pegs[0] || i == pegs[1] || i == pegs[2];
		gfloat        top[3], low[3];

		/* in the coordinates of the towel, whose corner is at its origin */
		top[0] = (gfloat) ((0.5 + across * (1.0 - gather)) * TOWEL_W + gather * 0.018 * cos (fold));
		top[1] = (gfloat) (-towel.hangs * (1.0 - 4.0 * across * across * 0.12) * (1.0 - gather) - gather * 0.03);
		top[2] = (gfloat) (gather * 0.018 * sin (fold));
		if (gather > 0.0 || peg)
			lrg_cloth_pin_at (cloth, i, top, 0.0f);
		else
			lrg_cloth_unpin (cloth, i);
		if (gather > 0.0)
		{
			/* the more it is turned the shorter it gets */
			const gdouble high = -TOWEL_L * (0.93 - 0.16 * turn / 20.7);
			gfloat        was[3];

			if (gather < 0.08 && t < 14.0)
			{
				/* where it hangs when the hand takes it */
				lrg_cloth_get_position (cloth, (TOWEL_R - 1u) * TOWEL_C + i, was);
				for (k = 0; k < 3; k++)
					stage->numbers[k] = 0.0;
			}
			low[0] = (gfloat) ((0.5 + across * (1.0 - gather)) * TOWEL_W + gather * 0.018 * cos (fold + turn));
			low[1] = (gfloat) (-TOWEL_L * (1.0 - gather) - towel.hangs * (1.0 - gather) + gather * high);
			low[2] = (gfloat) (gather * 0.018 * sin (fold + turn));
			lrg_cloth_pin_at (cloth, (TOWEL_R - 1u) * TOWEL_C + i, low, 0.0f);
		}
		else
			lrg_cloth_unpin (cloth, (TOWEL_R - 1u) * TOWEL_C + i);
	}
	/* the line, its pegs, the hands */
	{
		const gfloat hook_a[3] = { -1.0f, LINE_Y + 0.004f, 0 }, hook_b[3] = { 1.0f, LINE_Y + 0.004f, 0 };
		gfloat       last[3];

		memcpy (last, hook_a, sizeof last);
		for (i = 0; i < 4; i++)
		{
			gfloat at[3];

			if (i < 3)
			{
				const gdouble across = (gdouble) pegs[i] / (TOWEL_C - 1u) - 0.5;

				at[0] = (gfloat) across * TOWEL_W;
				at[1] = LINE_Y + 0.004f - (gfloat) (towel.hangs * (1.0 - 4.0 * across * across * 0.12) * (1.0 - gather));
				at[2] = 0;
				lrg_entity3d_set_position (stage->things[PEG + i], at);
			}
			else
				memcpy (at, hook_b, sizeof at);
			put_bar (stage->things[LINE_A + i], last, at, 0.0035f);
			memcpy (last, at, sizeof last);
		}
		lrg_entity3d_set_position (stage->things[LINE_A + 4u], far_down);
		for (i = 0; i < 2; i++)
		{
			const gfloat at[3] = { 0, i == 0 ? LINE_Y - 0.03f : LINE_Y - TOWEL_L * (0.93f - 0.16f * (gfloat) (turn / 20.7)), 0 };

			if (gather > 0.85)
				put_ball (stage->things[HANDS + i], at, 0.042f);
			else
				lrg_entity3d_set_position (stage->things[HANDS + i], far_down);
		}
	}
	/* the cloth as it hangs, each part as dark as it is wet */
	p = lrg_cloth_get_positions (cloth, &n);
	for (i = 0; i < BANDS && p != NULL; i++)
	{
		const guint   first = i * (TOWEL_R - 1u) / BANDS, last = (i + 1u) * (TOWEL_R - 1u) / BANDS;
		const gfloat  dark = (gfloat) (1.0 - 0.48 * MIN (towel.wet[i] / 1.4, 1.0));
		const gfloat  color[4] = { 0.80f * dark, 0.50f * dark, 0.36f * dark, 1 };

		show_net (stage->things[BAND + i], p + 3u * first * TOWEL_C, TOWEL_C, last - first + 1u);
		paint (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (stage->things[BAND + i], LRG_TYPE_MESH_RENDERER_COMPONENT)), color,
		       0.95f - 0.5f * (gfloat) MIN (towel.wet[i] / 2.4, 1.0), 0.0f);
		g_object_set (lrg_entity3d_get_component (stage->things[BAND + i], LRG_TYPE_MESH_RENDERER_COMPONENT), "double-sided", TRUE, NULL);
	}
	/* a drop is a twentieth of a millilitre; one of eight is drawn */
	while (towel.out > 8.0 * 5e-5 && p != NULL)
	{
		const guint at = turn > 1.0 ? ((TOWEL_R / 4u + (guint) g_random_int_range (0, TOWEL_R / 2)) * TOWEL_C + (guint) g_random_int_range (0, TOWEL_C))
		                            : (TOWEL_R - 1u) * TOWEL_C + (guint) g_random_int_range (0, TOWEL_C);

		let_drop (p[3 * at], p[3 * at + 1], p[3 * at + 2]);
		towel.out -= 8.0 * 5e-5;
	}
	for (i = 0; i < N_DROPS; i++)
	{
		gfloat *d = towel.drops[i];

		d[4] -= (gfloat) (G * dt);
		for (k = 0; k < 3; k++)
			d[k] += d[3 + k] * (gfloat) dt;
		if (d[1] > 0.004f)
			put_ball (towel.seen[i], d, 0.0045f);
		else
		{
			d[1] = -9.0f;
			lrg_entity3d_set_position (towel.seen[i], far_down);
		}
	}
	stage->numbers[0] = kg;
	g_strlcpy (stage->line[0], t < 4.0 ? "A towel, dry" : t < 10.0 ? "Water runs into it" : t < 13.0 ? "Soaked: what it cannot hold drips" : t < 20.2 ? "Wrung" : "Damp", sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "Cloth %.2f kg, water in it %.2f kg. The same wind all the time: the heavier it is the less it moves, and the line sags with it.",
	            kg / (1.0 + wet), kg * wet / (1.0 + wet));
	return t < 24.0;
}

/* ==========================================================================
 * 3: soft landings
 * ========================================================================== */

#define PILLOW_X (0.52f)
#define PILLOW_Y (0.17f)
#define PILLOW_Z (0.40f)
#define PNET     (57u)

static struct
{
	LrgEntity3D *pillow[3];
	LrgEntity3D *seen[3];
	LrgEntity3D  *thing[3];       /* the first is a feather */
	LrgAirForces *air;
	LrgEntity3D *vane;
	gdouble      sunk[3];
	gboolean     off;
} soft;

/* a pillow of the size of a box: |x|^2.6 + |z|^2.6 of its seam, plump in the middle */
static gfloat
plump (gdouble u,
       gdouble v)
{
	const gdouble in = 1.0 - pow (pow (fabs (u), 2.8) + pow (fabs (v), 2.8), 1.0);

	return in > 0.0 ? (gfloat) pow (in, 0.42) : 0.0f;
}

/* the net of a pillow, pressed down where @thing (half as wide as @half) stands with its
 * underside at @bottom */
static void
show_pillow (LrgEntity3D *seen,
             gfloat       x,
             gfloat       y,
             const gfloat *thing,
             gfloat       half,
             gfloat       bottom)
{
	g_autofree gfloat *p = g_new (gfloat, 3u * PNET * PNET * 2u);
	guint              r, c, side;

	for (side = 0; side < 2; side++)
		for (r = 0; r < PNET; r++)
			for (c = 0; c < PNET; c++)
			{
				const gdouble u = -cos (G_PI * c / (PNET - 1u)), v = -cos (G_PI * r / (PNET - 1u));
				/* its corners are drawn in between */
				const gdouble px = u * (1.0 - 0.10 * v * v) * PILLOW_X / 2, pz = v * (1.0 - 0.12 * u * u) * PILLOW_Z / 2;
				gfloat       *at = p + 3u * (((side == 0 ? r : 2u * PNET - 1u - r)) * PNET + c);
				gdouble       top = y + plump (u, v) * PILLOW_Y / 2;

				if (side == 0 && thing != NULL && bottom < y + PILLOW_Y / 2)
				{
					const gdouble dx = MAX (fabs (x + px - thing[0]) - half, 0.0), dz = MAX (fabs (pz - thing[2]) - half, 0.0);
					const gdouble near_it = exp (-(dx * dx + dz * dz) / (0.055 * 0.055));
					const gdouble pressed = bottom - 0.001;

					top -= MAX (top - pressed, 0.0) * near_it;
				}
				at[0] = x + (gfloat) px;
				at[1] = side == 0 ? (gfloat) top : y - plump (u, v) * PILLOW_Y / 2 * 0.98f;
				at[2] = (gfloat) pz;
			}
	show_net (seen, p, PNET, 2u * PNET);
}

#define BLOCK (0.19f)
#define SOFT_FALL (1.25f)
#define FEATHER_L (0.16f)
#define FEATHER_W (0.035f)
#define FEATHER_T (0.002f)

static void
soft_begin (Stage *stage)
{
	const gfloat linen[3][4] = { { 0.34f, 0.44f, 0.42f, 1 }, { 0.62f, 0.72f, 0.80f, 1 }, { 0.80f, 0.74f, 0.62f, 1 } };
	const gfloat clay[4] = { 0.62f, 0.25f, 0.17f, 1 }, iron[4] = { 0.16f, 0.17f, 0.18f, 1 }, white[4] = { 0.95f, 0.95f, 0.93f, 1 };
	guint        i;

	g_clear_object (&soft.air);
	memset (&soft, 0, sizeof soft);
	stage->numbers[15] = lrg_world3d_get_fixed_step (stage->world);
	for (i = 0; i < 3; i++)
	{
		const gfloat x = ((gfloat) i - 1.0f) * 0.68f;
		const gfloat size[3] = { PILLOW_X * 0.8f, PILLOW_Y, PILLOW_Z * 0.8f }, at[3] = { x, PILLOW_Y / 2, 0 };
		const gfloat brick[3] = { 0.24f, 0.071f, 0.115f }, block[3] = { BLOCK, BLOCK, BLOCK };
		const gfloat falls[3] = { x, PILLOW_Y + SOFT_FALL, 0 };

		soft.pillow[i] = add_box (stage, "Pillow", at, size, linen[i], 0.95f, 0, "soft-foam", LRG_DYNAMICS_BODY_STATIC);
		lrg_component_set_enabled (lrg_entity3d_get_component (soft.pillow[i], LRG_TYPE_MESH_RENDERER_COMPONENT), FALSE);
		soft.seen[i] = add_net (stage, linen[i], 0.95f);
		show_pillow (soft.seen[i], x, PILLOW_Y / 2, NULL, 0, 0);
		if (i == 1)
			soft.thing[i] = add_box (stage, "Brick", falls, brick, clay, 0.95f, 0, "brick", LRG_DYNAMICS_BODY_KINEMATIC);
		else if (i == 2)
			soft.thing[i] = add_box (stage, "Iron", falls, block, iron, 0.5f, 0.6f, "cast-iron", LRG_DYNAMICS_BODY_KINEMATIC);
	}
	{
		/* a feather is a thin stiff plate of next to nothing; the air of the engine
		 * holds it, tips it and lets it swing */
		const gfloat                falls[3] = { -0.68f, PILLOW_Y + SOFT_FALL, 0 }, plate[3] = { FEATHER_L, FEATHER_T, FEATHER_W }, round[3] = { 0.25f, 1.0f, 0.75f };
		const gfloat                axis[3] = { round[0] / 1.275f, round[1] / 1.275f, round[2] / 1.275f };
		g_autoptr(LrgAirFlow)       calm = lrg_air_flow_new (NULL);
		gfloat                      q[4];

		soft.thing[0] = add_box (stage, "Feather", falls, plate, white, 0.95f, 0, "down", LRG_DYNAMICS_BODY_KINEMATIC);
		lrg_component_set_enabled (lrg_entity3d_get_component (soft.thing[0], LRG_TYPE_MESH_RENDERER_COMPONENT), FALSE);
		lrg_math3d_quat_from_axis_angle (axis, 0.45f, q);
		lrg_entity3d_set_rotation (soft.thing[0], q);
		soft.air = lrg_air_forces_new (calm);
	}
	soft.vane = add_net (stage, white, 0.9f);
}

static gboolean
soft_step (Stage *stage)
{
	const gfloat from[3] = { 0.0f, 0.95f, 2.75f }, to[3] = { 0.0f, 0.66f, 0.0f };
	guint        i, c, r;

	look_from (stage, from, to);
	if (stage->time > 1.5 && !soft.off)
	{
		soft.off = TRUE;
		for (i = 0; i < 3; i++)
			lrg_rigid_body_component_set_body_kind (body_of (soft.thing[i]), LRG_DYNAMICS_BODY_DYNAMIC);
	}
	for (i = 1; i < 3; i++)
	{
		const gfloat x = ((gfloat) i - 1.0f) * 0.68f, tall = i == 1 ? 0.071f : BLOCK;
		gfloat       at[3];

		lrg_entity3d_get_world_position (soft.thing[i], at);
		soft.sunk[i] = MAX (PILLOW_Y - (at[1] - tall / 2), 0.0f);
		show_pillow (soft.seen[i], x, PILLOW_Y / 2, at, i == 1 ? 0.085f : BLOCK / 2, at[1] - tall / 2);
	}
	/* the feather: narrow at its ends, on both sides of a quill, bent a little */
	{
		static const gfloat up[3] = { 0, 1, 0 };
		gfloat              net[3 * 13 * 5], at[3], q[4], face[3];

		lrg_entity3d_get_world_position (soft.thing[0], at);
		lrg_entity3d_get_world_rotation (soft.thing[0], q);
		/* the side that is up is the one that gets the light */
		lrg_math3d_quat_rotate_vector (q, up, face);
		for (c = 0; c < 13; c++)
			for (r = 0; r < 5; r++)
			{
				const gfloat along = c / 12.0f, side = (r / 2.0f - 1.0f) * (face[1] < 0.0f ? -1.0f : 1.0f);
				const gfloat wide = 0.10f + 0.90f * powf (sinf ((gfloat) G_PI * powf ((along * 12 + 0.35f) / 12.7f, 0.75f)), 0.7f);
				const gfloat here[3] = { (along - 0.5f) * FEATHER_L, (face[1] < 0.0f ? -1.0f : 1.0f) * (0.012f * powf (2.0f * along - 1.0f, 2.0f) - 0.003f * side * side), side * wide * FEATHER_W / 2 };
				gfloat       turned[3];

				lrg_math3d_quat_rotate_vector (q, here, turned);
				net[3 * (r * 13 + c)] = at[0] + turned[0];
				net[3 * (r * 13 + c) + 1] = at[1] + 0.010f + turned[1];
				net[3 * (r * 13 + c) + 2] = at[2] + turned[2];
			}
		show_net (soft.vane, net, 13, 5);
	}
	g_strlcpy (stage->line[0], "Let go at the same moment: a feather, a brick, a block of iron", sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "%.2g g, %.1f kg and %.0f kg. The air holds up the feather; the brick sinks %.0f mm into its pillow, the iron %.0f mm of %.0f.",
	            1000.0 * lrg_weight_component_get_mass (weight_of (soft.thing[0])), lrg_weight_component_get_mass (weight_of (soft.thing[1])),
	            lrg_weight_component_get_mass (weight_of (soft.thing[2])), 1000.0 * soft.sunk[1], 1000.0 * soft.sunk[2], 1000.0 * PILLOW_Y);
	return stage->time < 6.0;
}

static void
soft_small (Stage *stage)
{
	(void) lrg_air_forces_apply (soft.air, lrg_world3d_get_physics (stage->world), (gfloat) stage->numbers[15]);
}

/* ==========================================================================
 * 4: a pillow and a brick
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
	const gfloat pillow[3] = { PILLOW_X * 0.86f, PILLOW_Y * 0.92f, PILLOW_Z * 0.9f }, pillow_at[3] = { -0.67f, 0.645f, 0 };
	const gfloat bucket[3] = { 0.20f, 0.20f, 0.20f }, bucket_at[3] = { -1.09f, 0.67f, 0 };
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
	{
		/* drawn as a pillow; for the board it is a box of the same size */
		show_pillow (stage->things[PILLOW], 0, 0, NULL, 0, 0);
	}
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
	if (stage->time > 2.5 && -left < right)
	{
		const gfloat a[3] = { can[0], 1.8f, 0 }, b[3] = { can[0], can[1] + 0.09f, 0 };

		lrg_weight_pour (lrg_weight_component_get_weight (weight_of (stage->things[BUCKET])), 0, 0.42 * stage->numbers[14]);
		put_bar (stage->things[STREAM], a, b, 0.006f);
		stage->numbers[2] = stage->time;
	}
	else
		lrg_entity3d_set_position (stage->things[STREAM], far_down);
	g_strlcpy (stage->line[0], stage->time < 2.5 ? "A pillow of down and a brick" : stage->numbers[2] == stage->time ? "Water runs into the can beside the pillow ..." : "... until both sides turn the board alike", sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "Left %.1f N m (pillow %.2f kg, can and water %.2f kg)   Right %.1f N m (brick %.2f kg)   Lean %.1f degrees", -left,
	            lrg_weight_component_get_mass (weight_of (stage->things[PILLOW])), lrg_weight_component_get_mass (weight_of (stage->things[BUCKET])), right,
	            lrg_weight_component_get_mass (weight_of (stage->things[BRICK])), -lean * 180.0 / G_PI);
	return stage->time < 13.0;
}

/* ==========================================================================
 * 5: steel and rubber on wood and tile
 * ========================================================================== */

static struct
{
	LrgEntity3D *ball[4];
	gdouble      top[4];         /* m it came back up, 0 while it falls */
	gdouble      last[4];
	gdouble      dent;
	gboolean     off;
} balls;

#define BALL_R (0.030f)
#define BALL_FALL (1.0f)
#define SLAB_Y (0.12f)

static const struct
{
	const gchar *of;
	const gchar *on;
	const gchar *name;
} bounced[4] = { { "hard-steel", "oak", "Steel on oak" }, { "rubber", "oak", "Rubber on oak" }, { "hard-steel", "tile", "Steel on tile" }, { "rubber", "tile", "Rubber on tile" } };

static gfloat
ball_x (guint i)
{
	return ((gfloat) i - 1.5f) * 0.36f + (i < 2 ? -0.10f : 0.10f);
}

static void
balls_begin (Stage *stage)
{
	const gfloat oak[4] = { 0.56f, 0.38f, 0.22f, 1 }, tile[4] = { 0.86f, 0.88f, 0.88f, 1 }, grout[4] = { 0.55f, 0.56f, 0.55f, 1 };
	const gfloat steel[4] = { 0.70f, 0.72f, 0.75f, 1 }, red[4] = { 0.75f, 0.13f, 0.10f, 1 };
	guint        i;

	memset (&balls, 0, sizeof balls);
	lrg_world3d_set_fixed_step (stage->world, 1.0f / 240.0f);
	stage->numbers[15] = 1.0 / 240.0;
	for (i = 0; i < 2; i++)
	{
		const gfloat size[3] = { 0.74f, SLAB_Y, 0.60f }, at[3] = { (ball_x (2 * i) + ball_x (2 * i + 1)) / 2, SLAB_Y / 2, 0 };
		gint         k;

		add_box (stage, i == 0 ? "Oak" : "Tile", at, size, i == 0 ? oak : tile, i == 0 ? 0.6f : 0.12f, 0, i == 0 ? "oak" : "tile", LRG_DYNAMICS_BODY_STATIC);
		for (k = -2; k <= 2 && i == 1; k++)
		{
			add_box (stage, "Joint", (const gfloat[3]) { at[0] + 0.148f * (gfloat) k, SLAB_Y + 0.0003f, 0 }, (const gfloat[3]) { 0.004f, 0.001f, 0.60f }, grout, 0.95f, 0, NULL, 0);
			if (abs (k) < 2)
				add_box (stage, "Joint", (const gfloat[3]) { at[0], SLAB_Y + 0.0003f, 0.15f * (gfloat) k }, (const gfloat[3]) { 0.74f, 0.001f, 0.004f }, grout, 0.95f, 0, NULL, 0);
		}
	}
	for (i = 0; i < 4; i++)
	{
		LrgEntity3D                      *entity = add_shape (stage, LRG_PRIMITIVE_UV_SPHERE, i % 2 == 0 ? steel : red, i % 2 == 0 ? 0.15f : 0.6f);
		g_autoptr(LrgColliderComponent3D) shape = lrg_collider_component3d_new_sphere (BALL_R);
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);
		g_autoptr(LrgWeightComponent)     weight = lrg_weight_component_new (bounced[i].of);
		const gfloat                      at[3] = { ball_x (i), SLAB_Y + BALL_R + BALL_FALL, 0 };

		if (i % 2 == 0)
			paint (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)), steel, 0.15f, 0.9f);
		g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT), "radius", BALL_R, NULL);
		g_object_set (body, "ccd", TRUE, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
		lrg_entity3d_set_position (entity, at);
		balls.ball[i] = stage->things[i] = entity;
	}
}

static gboolean
balls_step (Stage *stage)
{
	const gfloat from[3] = { 0.0f, 0.90f, 2.35f }, to[3] = { 0.0f, 0.46f, 0.0f };
	guint        i;

	look_from (stage, from, to);
	if (stage->time > 1.5 && !balls.off)
	{
		balls.off = TRUE;
		for (i = 0; i < 4; i++)
			lrg_rigid_body_component_set_body_kind (body_of (balls.ball[i]), LRG_DYNAMICS_BODY_DYNAMIC);
	}
	for (i = 0; i < 4; i++)
	{
		gfloat p[3];

		lrg_entity3d_get_position (balls.ball[i], p);
		/* the first time it comes back up */
		if (balls.off && balls.last[i] == 0.0 && p[1] < SLAB_Y + BALL_R + 0.05f)
			balls.last[i] = 1.0;
		else if (balls.last[i] == 1.0)
		{
			if (p[1] - SLAB_Y - BALL_R >= balls.top[i])
				balls.top[i] = p[1] - SLAB_Y - BALL_R;
			else if (stage->time > 2.1 && balls.top[i] > 0.0 && p[1] - SLAB_Y - BALL_R < balls.top[i] - 0.002)
				balls.last[i] = 2.0;
		}
	}
	g_strlcpy (stage->line[0], "Two balls, two floors", sizeof stage->line[0]);
	g_strlcpy (stage->line[1], "From 1 m; the heights are what the engine computes, not measurements. Rubber gives back much of the blow; oak takes most of what steel brings.", sizeof stage->line[1]);
	return stage->time < 8.0;
}

/* ==========================================================================
 * 6: a shelf, until it breaks
 * ========================================================================== */

#define N_BOOKS   (13u)
#define SHELF     (1.30f)
#define SHELF_H   (0.015f)
#define SHELF_Y   (0.95f)

static const gfloat spines[6][4] = {
	{ 0.45f, 0.12f, 0.11f, 1 }, { 0.12f, 0.24f, 0.38f, 1 }, { 0.17f, 0.32f, 0.20f, 1 }, { 0.72f, 0.58f, 0.32f, 1 }, { 0.26f, 0.18f, 0.30f, 1 }, { 0.78f, 0.76f, 0.70f, 1 }
};

static struct
{
	LrgEntity3D *board;
	LrgEntity3D *book[N_BOOKS];
	gfloat       wide[N_BOOKS];
	gfloat       high[N_BOOKS];
	LrgEntity3D *weight;
	gdouble      sag;            /* deepest */
	gdouble      carried;
	gdouble      strain;
} shelf;

static LrgShelfComponent *
shelf_of (void)
{
	return LRG_SHELF_COMPONENT (lrg_entity3d_get_component (shelf.board, LRG_TYPE_SHELF_COMPONENT));
}

static void
shelf_begin (Stage *stage)
{
	const gfloat wood[4] = { 0.74f, 0.55f, 0.34f, 1 }, side[4] = { 0.50f, 0.35f, 0.21f, 1 }, iron[4] = { 0.16f, 0.17f, 0.18f, 1 };
	const gfloat board[3] = { SHELF, SHELF_H, 0.26f }, board_at[3] = { 0, SHELF_Y, 0 };
	const gfloat block[3] = { 0.15f, 0.15f, 0.15f }, block_at[3] = { 0.12f, SHELF_Y + 2.4f, 0.0f };
	gfloat       x = -SHELF / 2 + 0.03f;
	guint        i;

	memset (&shelf, 0, sizeof shelf);
	shelf.board = add_box (stage, "Shelf", board_at, board, wood, 0.7f, 0, "pine", LRG_DYNAMICS_BODY_STATIC);
	{
		g_autoptr(LrgShelfComponent) bears = lrg_shelf_component_new ();

		lrg_entity3d_add_component (shelf.board, LRG_COMPONENT (bears));
	}
	for (i = 0; i < 2; i++)
	{
		const gfloat s = i == 0 ? -1.0f : 1.0f;
		const gfloat size[3] = { 0.03f, 1.45f, 0.30f }, at[3] = { s * (SHELF / 2 + 0.017f), 0.725f, 0 };
		const gfloat strip[3] = { 0.02f, 0.03f, 0.26f }, strip_at[3] = { s * (SHELF / 2 - 0.008f), SHELF_Y - 0.025f, 0 };

		add_box (stage, "Side", at, size, side, 0.7f, 0, "oak", LRG_DYNAMICS_BODY_STATIC);
		add_box (stage, "Strip", strip_at, strip, side, 0.7f, 0, "oak", LRG_DYNAMICS_BODY_STATIC);
	}
	for (i = 0; i < N_BOOKS; i++)
	{
		const gfloat size[3] = { shelf.wide[i] = 0.040f + 0.011f * (gfloat) ((i * 7) % 3), shelf.high[i] = 0.24f + 0.02f * (gfloat) ((i * 5) % 3), 0.18f };
		const gfloat at[3] = { x + size[0] / 2, SHELF_Y + SHELF_H / 2 + size[1] / 2 + 0.002f, 2.6f };

		shelf.book[i] = add_box (stage, "Book", at, size, spines[(i * 5) % 6], 0.7f, 0, "paper", LRG_DYNAMICS_BODY_KINEMATIC);
		x += size[0] + 0.0015f;
	}
	shelf.weight = add_box (stage, "Weight", block_at, block, iron, 0.45f, 0.6f, "cast-iron", LRG_DYNAMICS_BODY_KINEMATIC);
}

static gboolean
shelf_step (Stage *stage)
{
	const gfloat       from[3] = { 0.55f, 1.25f, 2.95f }, to[3] = { 0.0f, 0.62f, 0.0f };
	const gdouble      last = 1.0 + 0.32 * N_BOOKS + 0.8, falls = last + 3.0;
	LrgShelfComponent *bears = shelf_of ();
	guint              i, n = 0;

	look_from (stage, from, to);
	/* somebody puts in one book after the other */
	for (i = 0; i < N_BOOKS; i++)
	{
		const gdouble begin = 1.0 + 0.32 * i;
		const gdouble in = ease (stage->time, begin, begin + 0.45);
		gfloat        at[3];

		if (lrg_rigid_body_component_get_body_kind (body_of (shelf.book[i])) != LRG_DYNAMICS_BODY_KINEMATIC)
		{
			n++;
			continue;
		}
		lrg_entity3d_get_position (shelf.book[i], at);
		at[1] = SHELF_Y + SHELF_H / 2 + shelf.high[i] / 2 + 0.004f - (gfloat) (in * lrg_shelf_component_get_sag (bears) * 0.9);
		at[2] = (gfloat) (2.6 * (1.0 - in));
		lrg_entity3d_set_position (shelf.book[i], at);
		/* the hand has come to rest before it lets go */
		if (stage->time > begin + 0.55)
		{
			const gfloat still[3] = { 0, 0, 0 };

			lrg_rigid_body_component_set_body_kind (body_of (shelf.book[i]), LRG_DYNAMICS_BODY_DYNAMIC);
			lrg_rigid_body_component_set_linear_velocity (body_of (shelf.book[i]), still);
		}
	}
	if (stage->time > falls - 1.6 && lrg_rigid_body_component_get_body_kind (body_of (shelf.weight)) == LRG_DYNAMICS_BODY_KINEMATIC)
	{
		const gdouble in = ease (stage->time, falls - 1.6, falls - 0.4);
		const gfloat  at[3] = { 0.27f, SHELF_Y + 2.4f - 1.58f * (gfloat) in, 0.0f };

		lrg_entity3d_set_position (shelf.weight, at);
		if (stage->time > falls)
			lrg_rigid_body_component_set_body_kind (body_of (shelf.weight), LRG_DYNAMICS_BODY_DYNAMIC);
	}
	if (!lrg_shelf_component_is_broken (bears))
	{
		shelf.sag = lrg_shelf_component_get_sag (bears);
		shelf.carried = lrg_shelf_component_get_load (bears);
		shelf.strain = lrg_shelf_component_get_strain (bears);
	}
	g_strlcpy (stage->line[0], lrg_shelf_component_is_broken (bears) ? "The same iron let down gently it would have held" : stage->time > falls - 1.6 ? "24 kg of iron, let go 70 cm above it" : "A pine shelf, 15 mm thick, filled with books",
	           sizeof stage->line[0]);
	if (lrg_shelf_component_is_broken (bears))
		g_snprintf (stage->line[1], sizeof stage->line[1], "What falls presses many times harder than it weighs. The two halves weigh what their share of the board weighed.");
	else
		g_snprintf (stage->line[1], sizeof stage->line[1], "%u books, it bears %.1f kg: the middle hangs %.1f mm down, that is %.0f %% of what breaks it", n, shelf.carried, 1000.0 * shelf.sag, 100.0 * shelf.strain);
	return stage->time < falls + 4.0;
}

/* ==========================================================================
 * 7: what one person can push, and what falls over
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

#define N_PUSHED (4u)

static const struct
{
	const gchar *name;
	const gchar *made_of;
	gfloat       size[3];
	gfloat       color[4];
	gfloat       metallic;
	gdouble      inside;       /* kg */
	gfloat       hands;        /* m above the floor */
} pushed[N_PUSHED] = {
	{ "A cardboard box", "cardboard 4 mm", { 1.00f, 0.92f, 0.60f }, { 0.66f, 0.48f, 0.29f, 1 }, 0, 0.0, 0.85f },
	{ "A chest of drawers with clothes in it", "pine 20 mm", { 0.95f, 0.90f, 0.45f }, { 0.72f, 0.52f, 0.31f, 1 }, 0, 12.0, 0.78f },
	{ "A safe", "mild-steel 40 mm", { 0.60f, 0.85f, 0.60f }, { 0.20f, 0.24f, 0.25f, 1 }, 0.6f, 0.0, 0.80f },
	{ "A wardrobe, pushed high up", "oak 18 mm", { 0.42f, 1.95f, 0.95f }, { 0.43f, 0.27f, 0.15f, 1 }, 0, 9.0, 1.42f }
};

#define TURN (5.5)

static void
push_begin (Stage *stage)
{
	const gfloat suit[4] = { 0.19f, 0.30f, 0.44f, 1 }, skin[4] = { 0.78f, 0.58f, 0.46f, 1 }, shirt[4] = { 0.76f, 0.34f, 0.20f, 1 }, shoe[4] = { 0.13f, 0.12f, 0.12f, 1 };
	guint        i;

	for (i = 0; i < N_PUSHED; i++)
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
	const guint   which = MIN ((guint) (stage->time / TURN), N_PUSHED - 1u);
	const gdouble t = stage->time - which * TURN;
	const gdouble force = lrg_handling_get_push_force (0.6, FALSE, 75.0);
	LrgEntity3D  *thing = stage->things[which];
	const gfloat  push[3] = { 1, 0, 0 };
	const gfloat  walk[3] = { 1.1f, 0, 0 };
	const gfloat  half = pushed[which].size[0] / 2;
	gfloat        p[3];
	gfloat        turned[4];
	gfloat        hold[3];
	gdouble       tilt;
	gfloat        from[3] = { 0.45f, 1.25f, 3.9f }, to[3] = { 0.35f, 0.72f, 0.0f };
	LrgHandling   takes;
	gdouble       now;

	if ((guint) stage->numbers[0] != which || stage->numbers[0] < 0.0)
	{
		guint i;

		/* the next one is brought in */
		lrg_pusher_release (stage->man);
		for (i = 0; i < N_PUSHED; i++)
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
		stage->numbers[6] = 0.0;       /* it falls */
	}
	lrg_entity3d_get_world_position (thing, p);
	lrg_entity3d_get_world_rotation (thing, turned);
	tilt = 2.0 * atan2 (-turned[2], turned[3]);
	{
		/* where the hands are on it, also when it leans */
		const gdouble up = pushed[which].hands - pushed[which].size[1] / 2;

		hold[0] = (gfloat) (p[0] - half * cos (tilt) + up * sin (tilt));
		hold[1] = (gfloat) (p[1] + half * sin (tilt) + up * cos (tilt));
		hold[2] = 0.0f;
	}
	/* past its balance it falls by itself, and one lets go */
	if (tilt > 0.16)
		stage->numbers[6] = 1.0;
	from[0] = to[0] = -0.35f + MAX (p[0], 0.0f);
	from[0] += 0.35f;
	look_from (stage, from, to);
	{
		/* how far in front of the feet the hands are, by how the body leans */
		const gdouble lean = stage->numbers[4];
		const gdouble drop = 0.90 * cos (0.8 * lean) + 0.46 * cos (1.7 * lean + 0.05) - pushed[which].hands;
		const gdouble reach = 0.88 * sin (0.8 * lean) + 0.46 * sin (1.7 * lean + 0.05) + sqrt (MAX (0.53 * 0.53 - drop * drop, 0.0));
		const gdouble gap = hold[0] - reach - stage->numbers[1];
		gboolean      there;

		if (gap < 0.02)
			stage->numbers[5] = 1.0;       /* from now on the hands stay on it */
		there = stage->numbers[5] > 0.0 && stage->numbers[6] == 0.0;
		if (stage->numbers[6] > 0.0 && stage->numbers[7] == 0.0)
		{
			lrg_pusher_release (stage->man);
			stage->numbers[7] = hold[0];
		}
		if (stage->numbers[6] == 0.0)
			stage->numbers[7] = 0.0;

		if (there)
		{
			lrg_pusher_push (stage->man, lrg_rigid_body_component_get_body_id (body_of (thing)), hold, walk, (gfloat) (force * CLAMP ((t - 1.0) / 0.8, 0.05, 1.0)));
			/* the feet follow the thing, and go back when the body leans more */
			now = stage->numbers[1] + CLAMP (gap, -0.03, 0.03);
			stage->numbers[2] += now - stage->numbers[1];
			stage->numbers[1] = now;
		}
		else if (stage->numbers[6] == 0.0)
		{
			stage->numbers[1] += 1.1 * stage->numbers[14];
			stage->numbers[2] += 1.1 * stage->numbers[14];
		}
		stage->numbers[3] += ((there ? lrg_pusher_get_force (stage->man) : 0.0) - stage->numbers[3]) * 0.15;
		stage->numbers[4] += (0.16 + 0.20 * stage->numbers[3] / 200.0 - stage->numbers[4]) * 0.08;
		pose_man (stage, (gfloat) stage->numbers[1], stage->numbers[2], (gfloat) stage->numbers[4], stage->numbers[6] > 0.0 ? (gfloat) (stage->numbers[1] + 0.42) : (gfloat) (hold[0] - 0.03 - (there ? 0.0 : MIN (gap, 0.35))),
		          stage->numbers[6] > 0.0 ? 1.05f : there ? hold[1] : pushed[which].hands + 0.25f * (gfloat) MIN (gap, 1.0));
	}
	lrg_weight_component_get_handling (weight_of (thing), push, pushed[which].hands, -1.0, &takes);
	g_strlcpy (stage->line[0], pushed[which].name, sizeof stage->line[0]);
	g_snprintf (stage->line[1], sizeof stage->line[1], "%.*f kg weigh %.0f N. One person pushes with %.0f N of the %.0f N they can%s", takes.weight < 100.0 ? 1 : 0, takes.weight / G, takes.weight,
	            stage->numbers[3], force, t < 1.6 ? "." : lrg_dynamics_world_get_mass (lrg_world3d_get_physics (stage->world), lrg_rigid_body_component_get_body_id (body_of (thing))) > 300.0f ? ": it stays where it is." :
	            which == 3 ? (stage->numbers[6] > 0.0 ? ": it tips over before it slides." : ".") : ": it goes along.");
	return stage->time < N_PUSHED * TURN + 1.0;
}

static const struct
{
	void     (*begin) (Stage *stage);
	gboolean (*step)  (Stage *stage);
	void     (*small) (Stage *stage);      /* in every step of the world, not of the picture */
} scenes[N_SCENES] = {
	{ cubes_begin, cubes_step, cubes_small }, { towel_begin, towel_step, NULL }, { soft_begin, soft_step, soft_small }, { seesaw_begin, seesaw_step, NULL },
	{ balls_begin, balls_step, NULL }, { shelf_begin, shelf_step, NULL }, { push_begin, push_step, NULL }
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
	guint             n;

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
	for (n = 0; n < 8; n++)
	{
		stage->back[n] = -1.0;
		stage->fell[n] = 1e9;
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
			const gfloat      at[3] = { station_x (i), DECK, 0.52f };

			write_at (stage, at, cubes[i].name, 26);
			write_at (stage, at, mass, 50);
			if (stations[i].struck)
			{
				g_autofree gchar *dent = stations[i].dent > 1e-4 ? g_strdup_printf ("dent %.1f mm", 1000.0 * stations[i].dent) : g_strdup ("no mark");

				write_at (stage, at, dent, 74);
			}
		}
	else if (stage->scene == 1)
	{
		g_autofree gchar *shown = g_strdup_printf ("%.2f kg", fabs (stage->numbers[0]));
		const Vector2     size = MeasureTextEx (stage->font, shown, 54, 0);

		DrawRectangleRounded ((Rectangle) { WIDTH - 330, 60, 270, 96 }, 0.18f, 8, (Color) { 24, 34, 30, 235 });
		DrawTextEx (stage->font, shown, (Vector2) { WIDTH - 195 - size.x / 2, 80 }, 54, 0, (Color) { 150, 240, 170, 255 });
	}
	else if (stage->scene == 4)
		for (i = 0; i < 4; i++)
		{
			const gfloat at[3] = { ball_x (i), 0.0f, 0.40f }, high[3] = { ball_x (i) + 0.02f, SLAB_Y + 2 * BALL_R + (gfloat) balls.top[i], 0 };

			write_at (stage, at, bounced[i].name, 0);
			if (balls.last[i] >= 2.0)
			{
				g_autofree gchar *up = g_strdup_printf ("%.0f cm", 100.0 * balls.top[i]);

				write_at (stage, high, up, -8);
			}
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
	{
		const gfloat small = lrg_world3d_get_fixed_step (stage->world);
		const guint  n = (guint) (1.0f / 60.0f / small + 0.5f);
		guint        i;

		for (i = 0; i < MAX (n, 1u); i++)
		{
			if (scenes[stage->scene].small != NULL)
				scenes[stage->scene].small (stage);
			lrg_world3d_step (stage->world, small);
		}
	}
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
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "scene", 's', 0, G_OPTION_ARG_INT, &scene, "1 cubes, 2 towel, 3 pillows, 4 seesaw, 5 balls, 6 shelf, 7 pushing; 0 all", "N" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film, and its sound beside it", "FILE" },
		{ "picture", 'p', 0, G_OPTION_ARG_NONE, &timed, "One moment: then SECONDS FILE", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Folder of the examples' data", "DIR" },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, NULL, "What it costs", NULL },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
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
	g_option_context_set_description (context,
	                                  "Examples:\n"
	                                  "  weight                               all scenes in a window\n"
	                                  "  weight --scene 3 --film three.mp4    a film of one, with three.mp4.wav beside\n"
	                                  "  weight --scene 3 --picture 4 a.png   one moment\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("weight: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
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
