/* test-hair-contact.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hair touches everything: for each kind of thing in a level, how deep hair that is drawn is
 * in it at rest and when it comes fast, and how many strands go through it.  What is measured
 * is what is seen, all strands and not the guides, against the thing itself and not against
 * what the engine takes it for.  Nobody lists a collider here: the hair has to find it.
 *
 * LRG_HAIR_TABLE names a file that gets a line for each pair.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <libregnum.h>

#include "../src/person/lrg-person-component-private.h"

#define STEP (1.0f / 60.0f)
#define HEAD (0.1f)

/* a ball for a head */
static LrgMeshData *
new_ball (gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r, s;

	for (r = 0; r <= 24; r++)
		for (s = 0; s < 40; s++)
		{
			const gfloat a = (gfloat) G_PI * (gfloat) r / 24.0f, b = 2.0f * (gfloat) G_PI * (gfloat) s / 40.0f;

			lrg_mesh_data_add_vertex (mesh, radius * sinf (a) * sinf (b), radius * cosf (a), radius * sinf (a) * cosf (b));
		}
	for (r = 0; r < 24; r++)
		for (s = 0; s < 40; s++)
		{
			const guint a = r * 40 + s, b = r * 40 + (s + 1) % 40;

			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 40, b);
			if (r + 1 < 24)
				lrg_mesh_data_add_triangle (mesh, a, a + 40, b + 40);
		}
	lrg_mesh_data_weld (mesh, 1e-6f, 1e-4f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

/* a head with hair in a level */
typedef struct
{
	LrgWorld3D        *world;
	LrgEntity3D       *head;
	LrgGroomComponent *fur;
	LrgGroomMotion    *motion;
	LrgGroomCoat      *coat;
	gfloat             at[3];
	gfloat             yaw;
} Head;

static void
put_head (Head  *h,
          gfloat x,
          gfloat y,
          gfloat z,
          gfloat yaw)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       q[4];

	h->at[0] = x;
	h->at[1] = y;
	h->at[2] = z;
	h->yaw = yaw;
	lrg_math3d_quat_from_axis_angle (up, yaw, q);
	lrg_entity3d_set_position_xyz (h->head, x, y, z);
	lrg_entity3d_set_rotation (h->head, q);
}

static void
new_head (Head       *h,
          LrgWorld3D *world,
          gfloat      length)
{
	g_autoptr(LrgMeshData)   ball = new_ball (HEAD);
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("head");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomShape) top = lrg_groom_shape_new_sphere (0.0f, 0.06f, 0.0f, 0.09f);
	g_autoptr(GError)        error = NULL;

	memset (h, 0, sizeof *h);
	/* it hangs down all round */
	g_object_set (layer, "count", 2500, "length", length, "length-random", 0.1f, "width", 0.0003f, "segments", 14, "lift", 30.0f, "comb", 0.9f, "gravity", 4.0f, "clump", 0.2f,
	              "clump-size", 0.015f, "frizz", 0.0005f, "skin-offset", 0.004f, "root-depth", 0.001f, NULL);
	lrg_groom_layer_add_area (layer, top);
	lrg_groom_add_layer (groom, layer);
	h->coat = lrg_groom_grow (groom, ball, &error);
	g_assert_no_error (error);
	h->motion = lrg_groom_motion_new (h->coat, 0, 120, "human-hair", &error);
	g_assert_no_error (error);
	lrg_groom_motion_set_skin (h->motion, ball);
	h->fur = lrg_groom_component_new (h->coat);
	g_object_set (h->fur, "motion-response", 0.0f, NULL);
	lrg_groom_component_set_motion (h->fur, h->motion);
	h->head = lrg_entity3d_new_with_name ("Head");
	lrg_entity3d_add_component (h->head, LRG_COMPONENT (h->fur));
	lrg_world3d_add_entity (world, h->head);
	h->world = world;
	put_head (h, 0.0f, 1.5f, 0.0f, 0.0f);
}

static void
free_head (Head *h)
{
	g_clear_object (&h->fur);
	g_clear_object (&h->head);
	g_clear_object (&h->motion);
	g_clear_object (&h->coat);
}

/* what is drawn of it, in the world */
static LrgMeshData *
drawn (Head *h)
{
	LrgMeshData  *mesh = lrg_groom_coat_layer_to_mesh (h->coat, 0, LRG_GROOM_DETAIL_FULL);
	const gfloat *m = lrg_entity3d_peek_world_matrix (h->head);
	gfloat       *p;
	guint         i;

	g_assert_true (lrg_groom_motion_move_mesh (h->motion, mesh, LRG_GROOM_DETAIL_FULL, 1.0f));
	p = lrg_mesh_data_edit_positions (mesh);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		lrg_math3d_transform_point (m, p + (gsize) i * 3, p + (gsize) i * 3);
	return mesh;
}

/* how far a place is in the thing, below 0 outside */
typedef gfloat (*DeepFunc) (const gfloat *p,
                            gpointer      data);

typedef struct
{
	gdouble worst;      /* mm */
	gdouble share;      /* % of what is drawn that is deeper than half a millimetre */
	gdouble through;    /* % of the strands that go through it */
} Seen;

static void
look (Head          *h,
      DeepFunc       deep,
      LrgMeshSurface *surface,
      gpointer       data,
      Seen          *seen)
{
	g_autoptr(LrgMeshData) mesh = drawn (h);
	const gfloat          *p = lrg_mesh_data_get_positions (mesh, NULL), *uv = lrg_mesh_data_get_uvs (mesh, NULL);
	const guint            n = lrg_mesh_data_get_n_vertices (mesh);
	guint                  i, v, all = 0, in = 0, strands = 0, through = 0, per, every;
	LrgGroomMotionReport   report;

	lrg_groom_motion_get_report (h->motion, &report);
	per = n / report.strands;
	/* some 500 of them */
	every = MAX (report.strands / 500u, 1u);

	for (i = 0; deep != NULL && i < n; i += 3)
	{
		const gfloat d = deep (p + (gsize) i * 3, data);

		if (uv[(gsize) i * 2] < 0.12f)
			continue;
		all++;
		in += d > 0.0005f;
		seen->worst = MAX (seen->worst, 1000.0 * d);
	}
	seen->share = MAX (seen->share, 100.0 * in / MAX (all, 1u));
	for (i = 0; surface != NULL && i + per <= n; i += per * every)
	{
		gboolean     any = FALSE;
		const gfloat *last = NULL;

		strands++;
		for (v = i; v < i + per && !any; v++)
		{
			const gfloat *now = p + (gsize) v * 3;
			gfloat        way[3], l;
			LrgMeshPoint  hit;

			if (uv[(gsize) v * 2] < 0.12f || (v > i && uv[(gsize) v * 2] <= uv[(gsize) v * 2 - 2] + 1e-5f))
				continue;
			if (last != NULL)
			{
				way[0] = now[0] - last[0];
				way[1] = now[1] - last[1];
				way[2] = now[2] - last[2];
				l = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
				if (l > 1e-6f)
				{
					way[0] /= l;
					way[1] /= l;
					way[2] /= l;
					any = lrg_mesh_surface_ray_cast (surface, last, way, l, &hit);
				}
			}
			last = now;
		}
		through += any;
	}
	seen->through = MAX (seen->through, 100.0 * through / MAX (strands, 1u));
}

static void
say (const gchar *pair,
     const Seen  *rest,
     const Seen  *fast)
{
	const gchar *path = g_getenv ("LRG_HAIR_TABLE");

	g_test_message ("%s: at rest %.1f mm deep, %.2f %% of it in, %.1f %% of strands through; fast %.1f mm, %.2f %%, %.1f %%", pair, rest->worst, rest->share, rest->through, fast->worst,
	                fast->share, fast->through);
	if (path != NULL)
	{
		FILE *file = fopen (path, "a");

		if (file != NULL)
		{
			fprintf (file, "%s\t%.1f\t%.2f\t%.1f\t%.1f\t%.2f\t%.1f\n", pair, rest->worst, rest->share, rest->through, fast->worst, fast->share, fast->through);
			fclose (file);
		}
	}
}

/* a level with a head in it whose hair has come to rest */
static LrgWorld3D *
new_level (Head  *h,
           gfloat length)
{
	LrgWorld3D        *world = lrg_world3d_new ();
	LrgSubstanceParts *parts = lrg_substance_parts_ensure (G_OBJECT (world));

	lrg_substance_parts_set (parts, "strands", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (parts, "soft", LRG_SUBSTANCE_SWITCH_ON);
	lrg_world3d_ensure_physics (world);
	new_head (h, world, length);
	return world;
}

static void
steps (Head *h,
       guint n)
{
	while (n-- > 0)
		lrg_world3d_step (h->world, STEP);
}

static guint
add_body (Head            *h,
          LrgPhysicsShape *shape,
          LrgDynamicsBodyKind kind,
          gfloat           x,
          gfloat           y,
          gfloat           z)
{
	const gfloat      at[3] = { x, y, z };
	guint             body = 0;
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_dynamics_world_add_body (lrg_world3d_get_physics (h->world), shape, kind, kind == LRG_DYNAMICS_BODY_DYNAMIC ? 0.4f : 0.0f, at, NULL, &body, &error));
	g_assert_no_error (error);
	return body;
}

/* ==========================================================================
 * Bodies
 * ========================================================================== */

typedef struct
{
	gfloat at[3];
	gfloat size[3];
} Block;

static gfloat
in_block (const gfloat *p,
          gpointer      data)
{
	const Block *b = data;
	gfloat       in = G_MAXFLOAT;
	guint        k;

	for (k = 0; k < 3; k++)
		in = MIN (in, b->size[k] - fabsf (p[k] - b->at[k]));
	return in;
}

static gfloat
in_ball (const gfloat *p,
         gpointer      data)
{
	const Block *b = data;
	const gfloat x = p[0] - b->at[0], y = p[1] - b->at[1], z = p[2] - b->at[2];

	return b->size[0] - sqrtf (x * x + y * y + z * z);
}

/* the back of the head goes to a wall at 1.5 m/s and stays 3 cm before it */
static void
test_wall (void)
{
	Head                       h;
	g_autoptr(LrgWorld3D)      world = new_level (&h, 0.25f);
	Block                      wall = { { -0.6f, 1.5f, 0.0f }, { 0.1f, 1.0f, 1.0f } };
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (wall.size[0], wall.size[1], wall.size[2]);
	Seen                       rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                      i;

	(void) add_body (&h, shape, LRG_DYNAMICS_BODY_STATIC, wall.at[0], wall.at[1], wall.at[2]);
	steps (&h, 30);
	for (i = 0; i < 40; i++)
	{
		put_head (&h, MAX (-0.025f * (gfloat) i, -0.37f), 1.5f, 0.0f, 0.0f);
		steps (&h, 1);
		look (&h, in_block, NULL, &wall, &fast);
	}
	steps (&h, 90);
	look (&h, in_block, NULL, &wall, &rest);
	say ("a wall", &rest, &fast);
	g_assert_cmpfloat (rest.worst, <, 2.0);
	g_assert_cmpfloat (fast.worst, <, 6.0);
	g_assert_cmpfloat (fast.share, <, 1.0);
	free_head (&h);
}

/* a ball of 10 cm at 4 m/s through hanging hair; then one that rests in it */
static void
test_ball (void)
{
	Head                       h;
	g_autoptr(LrgWorld3D)      world = new_level (&h, 0.3f);
	Block                      ball = { { 0.0f, 1.28f, 0.0f }, { 0.05f, 0.0f, 0.0f } };
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_sphere (0.05f);
	const gfloat               speed[3] = { 0.0f, 0.0f, 4.0f }, none[3] = { 0.0f, 0.0f, 0.0f };
	Seen                       rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	LrgDynamicsWorld          *physics = lrg_world3d_get_physics (world);
	guint                      i, body;

	steps (&h, 30);
	body = add_body (&h, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.09f, 1.3f, -0.8f);
	for (i = 0; i < 24; i++)
	{
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, speed, NULL));
		steps (&h, 1);
		g_assert_true (lrg_dynamics_world_get_position (physics, body, ball.at, NULL));
		look (&h, in_ball, NULL, &ball, &fast);
	}
	/* and comes back slowly to where the hair hangs */
	for (i = 0; i < 90; i++)
	{
		const gfloat back[3] = { 0.0f, 0.0f, -(ball.at[2]) * 4.0f };

		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, i < 70 ? back : none, NULL));
		steps (&h, 1);
		g_assert_true (lrg_dynamics_world_get_position (physics, body, ball.at, NULL));
	}
	look (&h, in_ball, NULL, &ball, &rest);
	say ("a ball", &rest, &fast);
	g_assert_cmpfloat (rest.worst, <, 3.0);
	g_assert_cmpfloat (fast.worst, <, 12.0);
	g_assert_cmpfloat (fast.share, <, 1.0);
	free_head (&h);
}

/* a floor of triangles, onto which the hair comes down with the head */
static void
test_floor (void)
{
	Head                       h;
	g_autoptr(LrgWorld3D)      world = new_level (&h, 0.3f);
	const gfloat               corners[12] = { -3.0f, 0.0f, -3.0f, 3.0f, 0.0f, -3.0f, 3.0f, 0.0f, 3.0f, -3.0f, 0.0f, 3.0f };
	const guint                faces[6] = { 0, 2, 1, 0, 3, 2 };
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_triangle_mesh (corners, 12, faces, 6, &error);
	Block                      under = { { 0.0f, -5.0f, 0.0f }, { 50.0f, 5.0f, 50.0f } };
	Seen                       rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                      i;

	g_assert_no_error (error);
	(void) add_body (&h, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, 0.0f, 0.0f);
	put_head (&h, 0.0f, 0.7f, 0.0f, 0.0f);
	steps (&h, 30);
	for (i = 0; i < 30; i++)
	{
		put_head (&h, 0.0f, MAX (0.7f - 0.03f * (gfloat) i, 0.13f), 0.0f, 0.0f);
		steps (&h, 1);
		look (&h, in_block, NULL, &under, &fast);
	}
	steps (&h, 90);
	look (&h, in_block, NULL, &under, &rest);
	say ("a floor of triangles", &rest, &fast);
	/* a single strand that follows, far from all guides, may be in it */
	g_assert_cmpfloat (rest.share, <, 0.05);
	g_assert_cmpfloat (rest.worst, <, 15.0);
	g_assert_cmpfloat (fast.share, <, 0.2);
	free_head (&h);
}

/* ==========================================================================
 * Soft things
 * ========================================================================== */

static LrgMeshSurface *
surface_of (const gfloat  *points,
            guint          n_floats,
            const guint32 *triangles,
            guint          n_indices)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();

	(void) lrg_mesh_data_add_vertices (mesh, points, n_floats);
	(void) lrg_mesh_data_add_indices (mesh, triangles, n_indices);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return lrg_mesh_surface_new (mesh, NULL, NULL);
}

static gfloat
in_surface (const gfloat *p,
            gpointer      data)
{
	LrgMeshPoint near;
	gfloat       d;

	if (!lrg_mesh_surface_closest_point (data, p, 0.1f, &near))
		return -1.0f;
	d = (p[0] - near.position[0]) * near.normal[0] + (p[1] - near.position[1]) * near.normal[1] + (p[2] - near.position[2]) * near.normal[2];
	return d < 0.0f ? near.distance : -near.distance;
}

/* the head sinks into a pillow; its hair lies on that, and what is between them does not go */
static void
test_pillow (void)
{
	Head                           h;
	g_autoptr(LrgWorld3D)          world = new_level (&h, 0.2f);
	g_autoptr(LrgCushionComponent) pillow = lrg_cushion_component_new ();
	g_autoptr(LrgEntity3D)         bed = lrg_entity3d_new_with_name ("Pillow");
	g_autoptr(LrgPhysicsShape)     table = lrg_physics_shape_new_box (1.0f, 0.1f, 1.0f), skull = lrg_physics_shape_new_sphere (HEAD);
	LrgSoftBody                   *body;
	Seen                           rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                          i, round;
	gboolean                       ok;

	(void) add_body (&h, table, LRG_DYNAMICS_BODY_STATIC, 0.0f, 0.9f, 0.0f);
	g_object_set (pillow, "shape", "box", "size-x", 0.7f, "size-y", 0.14f, "size-z", 0.7f, "filling", "seat-foam", "cell", 0.07f, "sounds", FALSE, NULL);
	lrg_entity3d_add_component (bed, LRG_COMPONENT (pillow));
	lrg_entity3d_set_position_xyz (bed, 0.0f, 1.08f, 0.0f);
	lrg_world3d_add_entity (world, bed);
	round = add_body (&h, skull, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, 1.5f, 0.0f);
	steps (&h, 40);
	body = lrg_cushion_component_get_body (pillow);
	g_assert_nonnull (body);
	for (i = 0; i < 160; i++)
	{
		const gfloat               y = MAX (1.5f - 0.02f * (gfloat) i, 1.22f), at[3] = { 0.0f, y, 0.0f }, turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		guint                      n = 0, n_indices = 0;
		const gfloat              *points;
		const guint32             *triangles;
		g_autoptr(LrgMeshSurface)  skin = NULL;

		put_head (&h, 0.0f, y, 0.0f, 0.0f);
		ok = lrg_dynamics_world_set_pose (lrg_world3d_get_physics (world), round, at, turn, NULL);
		g_assert_true (ok);
		steps (&h, 1);
		if (i > 30 && i < 159)
			continue;
		points = lrg_soft_thing_get_points (LRG_SOFT_THING (body), &n);
		triangles = lrg_soft_body_get_triangles (body, &n_indices);
		skin = surface_of (points, n, triangles, n_indices);
		look (&h, in_surface, skin, skin, i <= 30 ? &fast : &rest);
	}
	say ("a pillow", &rest, &fast);
	/* right below the head hair is pressed between it and the pillow: that is what is in it */
	g_assert_cmpfloat (rest.share, <, 4.0);
	g_assert_cmpfloat (fast.share, <, 4.0);
	free_head (&h);
}

/* a blanket falls on the head: no hair comes out on its other side */
static void
test_cloth (void)
{
	Head                         h;
	g_autoptr(LrgWorld3D)        world = new_level (&h, 0.2f);
	g_autoptr(LrgClothComponent) sheet = lrg_cloth_component_new ();
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new_with_name ("Sheet");
	g_autoptr(LrgColliderComponent3D) round = lrg_collider_component3d_new_sphere (HEAD + 0.015f);
	g_autoptr(LrgRigidBodyComponent)  skull = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);
	const gfloat                 side[3] = { 1.0f, 0.0f, 0.0f };
	gfloat                       q[4];
	Seen                         rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                        i;

	/* what holds the blanket: a body of the head itself, which its hair does not mind.  It is
	 * larger than the head, as cloth does not feel hair and leaves it no room */
	lrg_entity3d_add_component (h.head, LRG_COMPONENT (round));
	lrg_entity3d_add_component (h.head, LRG_COMPONENT (skull));
	g_object_set (sheet, "columns", 33, "rows", 33, "width", 1.0f, "height", 1.0f, "pin-edges", 0, "thickness", 0.004f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (sheet));
	lrg_math3d_quat_from_axis_angle (side, -1.5707963f, q);
	lrg_entity3d_set_rotation (entity, q);
	lrg_entity3d_set_position_xyz (entity, -0.5f, 1.9f, -0.5f);
	steps (&h, 30);
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 150; i++)
	{
		LrgCloth                 *cloth;
		guint                     n = 0, n_indices = 0;
		const gfloat             *points;
		const guint32            *triangles;
		g_autoptr(LrgMeshSurface) skin = NULL;

		steps (&h, 1);
		cloth = lrg_cloth_component_get_cloth (sheet);
		if (cloth == NULL || (i % 3 != 0 && i != 149))
			continue;
		points = lrg_cloth_get_positions (cloth, &n);
		triangles = lrg_cloth_get_indices (cloth, &n_indices);
		skin = surface_of (points, n, triangles, n_indices);
		look (&h, NULL, skin, NULL, i < 90 ? &fast : &rest);
	}
	say ("a blanket", &rest, &fast);
	g_assert_cmpfloat (rest.through, <, 3.0);
	g_assert_cmpfloat (fast.through, <, 12.0);
	free_head (&h);
}

/* A cloth of @side m that is laid on the head and turned with it: a soft hat, a hood. */
static void
wear_cloth (const gchar *name,
            gfloat       side,
            guint        cells,
            gfloat       hair)
{
	Head                              h;
	g_autoptr(LrgWorld3D)             world = new_level (&h, hair);
	g_autoptr(LrgClothComponent)      sheet = lrg_cloth_component_new ();
	g_autoptr(LrgEntity3D)            entity = lrg_entity3d_new_with_name ("Worn");
	g_autoptr(LrgColliderComponent3D) round = lrg_collider_component3d_new_sphere (HEAD + 0.015f);
	g_autoptr(LrgRigidBodyComponent)  skull = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);
	const gfloat                      across[3] = { 1.0f, 0.0f, 0.0f };
	gfloat                            q[4];
	Seen                              rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                             i;

	lrg_entity3d_add_component (h.head, LRG_COMPONENT (round));
	lrg_entity3d_add_component (h.head, LRG_COMPONENT (skull));
	g_object_set (sheet, "columns", cells, "rows", cells, "width", side, "height", side, "pin-edges", 0, "thickness", 0.004f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (sheet));
	lrg_math3d_quat_from_axis_angle (across, -1.5707963f, q);
	lrg_entity3d_set_rotation (entity, q);
	lrg_entity3d_set_position_xyz (entity, -0.5f * side, 1.5f + HEAD + 0.06f, -0.5f * side);
	steps (&h, 30);
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 210; i++)
	{
		LrgCloth                 *cloth;
		guint                     n = 0, n_indices = 0;
		const gfloat             *points;
		const guint32            *triangles;
		g_autoptr(LrgMeshSurface) skin = NULL;
		const gfloat              t = CLAMP (((gfloat) i - 80.0f) / 40.0f, 0.0f, 1.0f);

		/* it lies there; then 50 degrees in two thirds of a second */
		put_head (&h, 0.0f, 1.5f, 0.0f, 0.87f * t * t * (3.0f - 2.0f * t));
		steps (&h, 1);
		cloth = lrg_cloth_component_get_cloth (sheet);
		if (cloth == NULL || i < 60 || (i % 4 != 0 && i != 209) || (i > 140 && i != 209))
			continue;
		points = lrg_cloth_get_positions (cloth, &n);
		triangles = lrg_cloth_get_indices (cloth, &n_indices);
		skin = surface_of (points, n, triangles, n_indices);
		look (&h, NULL, skin, NULL, i < 209 ? &fast : &rest);
	}
	say (name, &rest, &fast);
	/* it is on the head still, and hangs down over the hair */
	{
		guint         n = 0, k;
		const gfloat *points = lrg_cloth_get_positions (lrg_cloth_component_get_cloth (sheet), &n);
		gfloat        high = -G_MAXFLOAT, low = G_MAXFLOAT;

		for (k = 0; k < n / 3; k++)
		{
			high = MAX (high, points[3 * k + 1]);
			low = MIN (low, points[3 * k + 1]);
		}
		g_test_message ("it is between %.0f mm below and %.0f mm above the middle of the head", 1000.0 * (1.5 - low), 1000.0 * (high - 1.5));
		g_assert_cmpfloat (high, >, 1.5f + HEAD);
		g_assert_cmpfloat (low, <, 1.5f + 0.3f * HEAD);
	}
	/* the bounds of the blanket */
	g_assert_cmpfloat (rest.through, <, 3.0);
	g_assert_cmpfloat (fast.through, <, 12.0);
	free_head (&h);
}

static void
test_soft_hat (void)
{
	wear_cloth ("a soft hat of cloth", 0.36f, 19, 0.2f);
}

static void
test_hood (void)
{
	wear_cloth ("a hood of cloth", 0.75f, 27, 0.2f);
}

static gfloat
in_rope (const gfloat *p,
         gpointer      data)
{
	LrgRope      *rope = data;
	guint         n = 0, i;
	const gfloat *q = lrg_rope_get_points (rope, &n);
	gfloat        best = G_MAXFLOAT;

	for (i = 0; i + 3 < 3 * n; i += 3)
	{
		const gfloat e[3] = { q[i + 3] - q[i], q[i + 4] - q[i + 1], q[i + 5] - q[i + 2] }, o[3] = { p[0] - q[i], p[1] - q[i + 1], p[2] - q[i + 2] };
		const gfloat t = CLAMP ((o[0] * e[0] + o[1] * e[1] + o[2] * e[2]) / MAX (e[0] * e[0] + e[1] * e[1] + e[2] * e[2], 1e-9f), 0.0f, 1.0f);
		const gfloat x = o[0] - t * e[0], y = o[1] - t * e[1], z = o[2] - t * e[2];

		best = MIN (best, x * x + y * y + z * z);
	}
	return 0.02f - sqrtf (best);
}

/* a rope of 4 cm that the head swings its hair against */
static void
test_rope (void)
{
	Head                        h;
	g_autoptr(LrgWorld3D)       world = new_level (&h, 0.3f);
	g_autoptr(LrgRopeComponent) rope = lrg_rope_component_new ();
	g_autoptr(LrgEntity3D)      entity = lrg_entity3d_new_with_name ("Rope");
	Seen                        rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                       i;

	g_object_set (rope, "from-x", 0.3f, "from-y", 1.70f, "from-z", -0.8f, "to-x", 0.3f, "to-y", 1.70f, "to-z", 0.8f, "radius", 0.02f, "segments", 60, "length", 1.6f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (rope));
	lrg_world3d_add_entity (world, entity);
	steps (&h, 40);
	g_assert_nonnull (lrg_rope_component_get_rope (rope));
	for (i = 0; i < 160; i++)
	{
		put_head (&h, MIN (0.03f * (gfloat) i, 0.27f), 1.5f, 0.0f, 0.0f);
		steps (&h, 1);
		if (i < 30)
			look (&h, in_rope, NULL, lrg_rope_component_get_rope (rope), &fast);
	}
	look (&h, in_rope, NULL, lrg_rope_component_get_rope (rope), &rest);
	say ("a rope", &rest, &fast);
	/* it is where the hair would hang */
	{
		guint         n = 0;
		const gfloat *p = lrg_rope_get_points (lrg_rope_component_get_rope (rope), &n) + 3 * (n / 2);

		g_test_message ("the rope is %.0f mm beside the middle of the head and %.0f mm below", 1000.0 * (p[0] - h.at[0]), 1000.0 * (h.at[1] - p[1]));
		g_assert_cmpfloat (fabsf (p[0] - h.at[0]), <, HEAD);
		g_assert_cmpfloat (h.at[1] - p[1], >, HEAD);
		g_assert_cmpfloat (h.at[1] - p[1], <, 0.25f);
	}
	g_assert_cmpfloat (rest.share, <, 0.3);
	g_assert_cmpfloat (fast.share, <, 1.5);
	free_head (&h);
}

/* ==========================================================================
 * Hair and people
 * ========================================================================== */

/* how much of the hair of @a is on the far side of the middle between two heads */
static gdouble
beyond (Head  *a,
        gfloat middle,
        gfloat sign,
        gdouble *worst)
{
	g_autoptr(LrgMeshData) mesh = drawn (a);
	const gfloat          *p = lrg_mesh_data_get_positions (mesh, NULL);
	const guint            n = lrg_mesh_data_get_n_vertices (mesh);
	guint                  i, in = 0;

	for (i = 0; i < n; i++)
	{
		const gfloat over = sign * (p[(gsize) i * 3 + 2] - middle);

		in += over > 0.01f;
		*worst = MAX (*worst, 1000.0 * over);
	}
	return 100.0 * in / n;
}

/* two heads come together at 1 m/s: the hair of one stays before that of the other */
static void
test_other_hair (void)
{
	Head                  h, other;
	g_autoptr(LrgWorld3D) world = new_level (&h, 0.3f);
	Seen                  rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint                 i;

	new_head (&other, world, 0.3f);
	put_head (&h, 0.0f, 1.5f, -0.35f, 0.0f);
	put_head (&other, 0.0f, 1.5f, 0.35f, 0.0f);
	steps (&h, 30);
	for (i = 0; i < 120; i++)
	{
		const gfloat z = MAX (0.35f - 0.0085f * (gfloat) i, 0.12f);

		put_head (&h, 0.0f, 1.5f, -z, 0.0f);
		put_head (&other, 0.0f, 1.5f, z, 0.0f);
		steps (&h, 1);
		if (i > 10 && i < 40)
		{
			fast.share = MAX (fast.share, beyond (&h, 0.0f, 1.0f, &fast.worst));
			fast.share = MAX (fast.share, beyond (&other, 0.0f, -1.0f, &fast.worst));
		}
	}
	rest.share = MAX (beyond (&h, 0.0f, 1.0f, &rest.worst), beyond (&other, 0.0f, -1.0f, &rest.worst));
	say ("hair of somebody else", &rest, &fast);
	/* it does mix a little where they touch */
	g_assert_cmpfloat (rest.share, <, 10.0);
	g_assert_cmpfloat (fast.share, <, 10.0);
	free_head (&other);
	free_head (&h);
}

/* somebody of the examples */
typedef struct
{
	LrgEntity3D        *entity;
	LrgPersonComponent *person;
} Who;

static void
new_person (Who         *who,
            LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       z,
            gfloat       yaw)
{
	g_autofree gchar *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", name, NULL);
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat            q[4];

	who->entity = lrg_entity3d_new ();
	who->person = lrg_person_component_new (path);
	g_object_set (who->person, "wait", TRUE, NULL);
	lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->person));
	lrg_math3d_quat_from_axis_angle (up, yaw, q);
	lrg_entity3d_set_rotation (who->entity, q);
	lrg_entity3d_set_position_xyz (who->entity, x, 0.0f, z);
	lrg_world3d_add_entity (world, who->entity);
	/* the world has them from here on */
	g_object_unref (who->person);
	g_object_unref (who->entity);
}

/* the hair of a person as a head to look at; the head itself is a child of theirs */
static void
find_hair (Head       *h,
           LrgWorld3D *world,
           Who        *who)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (who->entity);
	guint                i;

	memset (h, 0, sizeof *h);
	for (i = 0; i < children->len; i++)
	{
		LrgComponent *fur = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

		if (fur == NULL || lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur)) == NULL)
			continue;
		h->head = g_object_ref (g_ptr_array_index (children, i));
		h->fur = (LrgGroomComponent *) g_object_ref (fur);
		h->motion = g_object_ref (lrg_groom_component_get_motion (h->fur));
		h->coat = g_object_ref (lrg_groom_component_get_coat (h->fur));
	}
	h->world = world;
	g_assert_nonnull (h->motion);
}

/* the parts of somebody whose names begin with @prefix, as they stand now, in the world */
static LrgMeshSurface *
skin_of (Who         *who,
         const gchar *prefix)
{
	LrgPerson             *person = lrg_person_component_get_person (who->person);
	const gfloat          *m = lrg_entity3d_peek_world_matrix (who->entity);
	g_autoptr(LrgMeshData) all = lrg_mesh_data_new ();
	guint                  n = 0, i, v, j, k;
	const gfloat          *palette = _lrg_person_component_get_palette (who->person, &n);

	for (i = 0; i < lrg_person_get_n_parts (person); i++)
	{
		const LrgMeshData *part = lrg_person_get_part_mesh (person, i, 0);
		const guint16     *joints;
		const gfloat      *weights, *p;
		const guint32     *t;
		g_autofree gfloat *now = NULL;
		gsize              n_t, f;
		guint              first, many;

		if (!g_str_has_suffix (lrg_person_get_part_name (person, i), prefix) || part == NULL)
			continue;
		joints = lrg_mesh_data_get_joints (part, NULL);
		weights = lrg_mesh_data_get_weights (part, NULL);
		p = lrg_mesh_data_get_positions (part, NULL);
		t = lrg_mesh_data_get_indices (part, &n_t);
		many = lrg_mesh_data_get_n_vertices (part);
		now = g_new0 (gfloat, 3 * (gsize) many);
		for (v = 0; v < many; v++)
		{
			gfloat own[3] = { 0.0f, 0.0f, 0.0f };

			for (j = 0; j < 4; j++)
			{
				gfloat q[3];

				lrg_math3d_transform_point (palette + 16 * (gsize) joints[4 * v + j], p + 3 * (gsize) v, q);
				for (k = 0; k < 3; k++)
					own[k] += weights[4 * v + j] * q[k];
			}
			lrg_math3d_transform_point (m, own, now + 3 * (gsize) v);
		}
		first = lrg_mesh_data_add_vertices (all, now, 3 * (gsize) many);
		for (f = 0; f + 2 < n_t; f += 3)
			lrg_mesh_data_add_triangle (all, first + t[f], first + t[f + 1], first + t[f + 2]);
	}
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (all), >, 0);
	lrg_mesh_data_compute_normals (all, 180.0f);
	return lrg_mesh_surface_new (all, NULL, NULL);
}

static LrgWorld3D *
new_people (Who  *who,
            Who  *other,
            Head *h)
{
	LrgWorld3D *world = lrg_world3d_new ();
	guint       i;

	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "strands", LRG_SUBSTANCE_SWITCH_ON);
	lrg_world3d_ensure_physics (world);
	new_person (who, world, "soft/robin.person.yaml", 0.0f, 0.0f, 0.0f);
	if (other != NULL)
		new_person (other, world, "soft/robin.person.yaml", -0.42f, 0.0f, 0.0f);
	for (i = 0; i < 40; i++)
		lrg_world3d_step (world, STEP);
	find_hair (h, world, who);
	return world;
}

static void
free_who (Who *who)
{
	g_clear_object (&who->person);
	g_clear_object (&who->entity);
}

/* @who's right hand goes through the hair of @h, from the crown down, twice, and stays in it */
static void
comb_through (Head        *h,
              Who         *who,
              const gchar *pair,
              gfloat       back,
              gfloat       aside)
{
	Seen  rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	guint i;

	for (i = 0; i < 150; i++)
	{
		const gfloat down = i < 120 ? fmodf ((gfloat) i, 60.0f) / 60.0f : 0.5f;
		const gfloat to[3] = { back, 1.68f - 0.30f * down, aside };

		g_assert_true (lrg_person_component_reach (who->person, "hand.R", to, 1.0f));
		lrg_world3d_step (h->world, STEP);
		if (i > 20 && i < 120 && i % 5 == 0)
		{
			g_autoptr(LrgMeshSurface) arm = skin_of (who, "right arm");

			look (h, in_surface, arm, arm, &fast);
		}
	}
	for (i = 0; i < 40; i++)
		lrg_world3d_step (h->world, STEP);
	{
		g_autoptr(LrgMeshSurface) arm = skin_of (who, "right arm");

		look (h, in_surface, arm, arm, &rest);
	}
	say (pair, &rest, &fast);
	g_assert_cmpfloat (rest.share, <, 1.0);
	g_assert_cmpfloat (fast.share, <, 1.5);
}

/* one's own hand */
/* Somebody whose hair is switched off, or too far off to move, leaves none of it in the air: another
 * who goes through the place moves as if nobody had been there. */
static void
test_ghost (void)
{
	guint                 with, i, n, m;
	g_autofree gfloat    *bare = NULL;

	for (with = 0; with < 2; with++)
	{
		Head                  h, other;
		g_autoptr(LrgWorld3D) world = new_level (&h, 0.3f);
		const gfloat         *shifts;

		put_head (&h, 0.0f, 1.5f, -1.5f, 0.0f);
		if (with)
		{
			new_head (&other, world, 0.3f);
			put_head (&other, 0.0f, 1.5f, 0.0f, 0.0f);
		}
		steps (&h, 20);
		if (with)
			lrg_component_set_enabled (LRG_COMPONENT (other.fur), FALSE);
		steps (&h, 20);
		for (i = 0; i < 40; i++)
		{
			put_head (&h, 0.0f, 1.5f, MIN (-1.5f + 0.04f * (gfloat) i, -0.1f), 0.0f);
			steps (&h, 1);
		}
		shifts = lrg_groom_motion_get_shifts (h.motion, &n, &m);
		if (!with)
			bare = g_memdup2 (shifts, (gsize) n * m * 4 * sizeof *shifts);
		else
		{
			g_assert_cmpmem (shifts, (gsize) n * m * 4 * sizeof *shifts, bare, (gsize) n * m * 4 * sizeof *bare);
			free_head (&other);
		}
		free_head (&h);
	}
}

static void
test_own_hand (void)
{
	Who                   who;
	Head                  h;
	g_autoptr(LrgWorld3D) world = new_people (&who, NULL, &h);

	comb_through (&h, &who, "the own hand", 0.0f, 0.12f);
	free_head (&h);
	free_who (&who);
}

/* somebody who stands behind them */
static void
test_other_hand (void)
{
	Who                   who, other;
	Head                  h;
	g_autoptr(LrgWorld3D) world = new_people (&who, &other, &h);

	comb_through (&h, &other, "the hand of somebody else", -0.12f, 0.03f);
	free_head (&h);
	free_who (&who);
	free_who (&other);
}

/* how fast the tips of the guides go beside their roots, m/s: the mean of them all, and how many of them in 100
 * are faster than 50 cm/s, over @n steps */
static void
restless (Head    *h,
          guint    n,
          gdouble *out_mean,
          gdouble *out_jump)
{
	LrgSoftRods        *rods = lrg_groom_motion_get_rods (h->motion);
	const guint         strands = lrg_soft_rods_get_n_strands (rods);
	g_autofree gfloat  *before = g_new0 (gfloat, (gsize) strands * 3);
	guint               i, k, jumps = 0;
	gdouble             sum = 0.0;

	for (k = 0; k <= n; k++)
	{
		const gfloat *points;

		if (k > 0)
			lrg_world3d_step (h->world, STEP);
		rods = lrg_groom_motion_get_rods (h->motion);
		points = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
		for (i = 0; i < strands; i++)
		{
			const gfloat *p;
			gfloat        d[3], fast;
			guint         first, many, c;

			if (!lrg_soft_rods_get_strand (rods, i, &first, &many))
				continue;
			p = points + 3 * (gsize) first;
			for (c = 0; c < 3; c++)
			{
				const gfloat now = p[3 * (many - 1u) + c] - p[c];

				d[c] = now - before[3 * i + c];
				before[3 * i + c] = now;
			}
			fast = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / STEP;
			if (k == 0)
				continue;
			sum += fast;
			jumps += fast > 0.5f;
		}
	}
	*out_mean = sum / (gdouble) (n * strands);
	*out_jump = 100.0 * jumps / (gdouble) (n * strands);
}

/* Hair that lies in a collar comes to rest: it is not thrown to and fro between the two sides
 * of it for good. */
static void
test_still (void)
{
	g_autofree gchar     *from = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "coat-water", "kim.person.yaml", NULL);
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgPersonComponent) person = lrg_person_component_new (from);
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
	g_autoptr(GPtrArray)  children = NULL;
	Head                  h;
	const gfloat          up[3] = { 0.0f, 1.0f, 0.0f };
	gdouble               mean, jump;
	guint                 i;

	memset (&h, 0, sizeof h);
	h.world = world;
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "strands", LRG_SUBSTANCE_SWITCH_ON);
	lrg_world3d_ensure_physics (world);
	g_object_set (person, "wait", TRUE, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 264; i++)
	{
		const gfloat t = CLAMP (((gfloat) i - 60.0f) / 24.0f, 0.0f, 1.0f);
		gfloat       q[4];

		lrg_math3d_quat_from_axis_angle (up, 1.22f * t * t * (3.0f - 2.0f * t), q);
		lrg_entity3d_set_rotation (entity, q);
		lrg_world3d_step (world, STEP);
	}
	children = lrg_entity3d_get_children (entity);
	for (i = 0; i < children->len && h.motion == NULL; i++)
	{
		LrgComponent *fur = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

		if (fur != NULL)
			h.motion = lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur));
	}
	g_assert_nonnull (h.motion);
	restless (&h, 60, &mean, &jump);
	g_test_message ("three seconds after a turn, hair in a collar: tips go at %.0f mm/s in the mean, %.2f %% of them jump", 1000.0 * mean, jump);
	g_assert_cmpfloat (mean, <, 0.025);
	g_assert_cmpfloat (jump, <, 0.2);
}

/* long hair on the shirt, when they turn */
static void
test_clothes (void)
{
	Who                   who;
	Head                  h;
	g_autoptr(LrgWorld3D) world = new_people (&who, NULL, &h);
	Seen                  rest = { 0.0, 0.0, 0.0 }, fast = { 0.0, 0.0, 0.0 };
	const gfloat          up[3] = { 0.0f, 1.0f, 0.0f };
	guint                 i;

	for (i = 0; i < 240; i++)
	{
		const gfloat t = CLAMP ((gfloat) i / 21.0f, 0.0f, 1.0f);
		gfloat       q[4];

		lrg_math3d_quat_from_axis_angle (up, 1.2f * t * t * (3.0f - 2.0f * t), q);
		lrg_entity3d_set_rotation (who.entity, q);
		lrg_world3d_step (world, STEP);
		if ((i < 60 && i % 5 == 0) || i == 239)
		{
			g_autoptr(LrgMeshSurface) shirt = skin_of (&who, "shirt");

			look (&h, in_surface, shirt, shirt, i < 60 ? &fast : &rest);
		}
	}
	say ("the own clothes", &rest, &fast);
	g_assert_cmpfloat (rest.share, <, 1.0);
	g_assert_cmpfloat (fast.share, <, 1.5);
	g_assert_cmpfloat (fast.through, <, 8.0);
	free_head (&h);
	free_who (&who);
}

/* Hair that was drawn once and that nobody looks at any more is worked out as coarsely as from afar.
 * It hangs on: when somebody looks again it is where it would have been.  Where nothing is ever drawn
 * it is as fine as in every picture. */
static void
test_unseen (void)
{
	gfloat            *was[3] = { NULL };
	gdouble            took[3] = { 0.0 }, off[2] = { 0.0 };
	guint              n = 0, i, k, f;

	/* 0: never drawn, 1: in every picture, 2: in the first one and the last few */
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
		g_autoptr(LrgRenderList) list = lrg_render_list_new ();
		g_autoptr(LrgCamera3D)   camera = lrg_camera3d_new ();
		LrgGroomMotionReport     r;
		Head                     h;

		new_head (&h, world, 0.2f);
		lrg_camera3d_set_position_xyz (camera, 0.0f, 1.5f, 1.0f);
		for (f = 0; f < 240; f++)
		{
			if (i == 1 || (i == 2 && (f == 0 || f >= 200)))
				lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
			put_head (&h, 0.0f, 1.5f, 0.0f, 0.5f * sinf (0.05f * f) * (f < 180));
			lrg_world3d_step (world, 1.0f / 60.0f);
			lrg_groom_motion_get_report (h.motion, &r);
			took[i] += f >= 80 && f < 180 ? r.milliseconds / 100.0 : 0.0;
		}
		{
			g_autoptr(LrgMeshData) mesh = drawn (&h);
			const gfloat          *p = lrg_mesh_data_get_positions (mesh, NULL);

			n = 3 * lrg_mesh_data_get_n_vertices (mesh);
			was[i] = g_memdup2 (p, n * sizeof (gfloat));
		}
		free_head (&h);
	}
	for (i = 1; i < 3; i++)
		for (k = 0; k < n; k++)
			off[i - 1u] = MAX (off[i - 1u], (gdouble) fabsf (was[i][k] - was[0][k]));
	for (i = 0; i < 3; i++)
		g_free (was[i]);
	g_test_message ("a step takes %.2f ms never drawn, %.2f in every picture, %.2f unseen; off by %.4f and %.4f m", took[0], took[1], took[2], off[0], off[1]);
	g_assert_cmpfloat (off[0], ==, 0.0);
	g_assert_cmpfloat (off[1], >, 0.0);
	g_assert_cmpfloat (off[1], <, 0.03);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/hair-contact/wall", test_wall);
	g_test_add_func ("/hair-contact/ball", test_ball);
	g_test_add_func ("/hair-contact/floor", test_floor);
	g_test_add_func ("/hair-contact/pillow", test_pillow);
	g_test_add_func ("/hair-contact/cloth", test_cloth);
	g_test_add_func ("/hair-contact/soft-hat", test_soft_hat);
	g_test_add_func ("/hair-contact/hood", test_hood);
	g_test_add_func ("/hair-contact/rope", test_rope);
	g_test_add_func ("/hair-contact/other-hair", test_other_hair);
	g_test_add_func ("/hair-contact/clothes", test_clothes);
	g_test_add_func ("/hair-contact/still", test_still);
	g_test_add_func ("/hair-contact/ghost", test_ghost);
	g_test_add_func ("/hair-contact/own-hand", test_own_hand);
	g_test_add_func ("/hair-contact/other-hand", test_other_hand);
	g_test_add_func ("/hair-contact/unseen", test_unseen);
	return g_test_run ();
}
