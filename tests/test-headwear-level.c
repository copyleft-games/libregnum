/* test-headwear-level.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody in a level who wears something on their head: hair that swings stays under it, wind
 * and blows take it off, it falls and lies there, and the hair gets up again.  All bounds were
 * set before the first run; where one was changed the reason stands beside it.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "headwear-through.h"

typedef struct
{
	gchar                *folder;
	LrgWorld3D           *world;
	LrgEntity3D          *who;
	LrgPersonComponent   *person;
	LrgHeadwearComponent *worn;
	guint                 off;
	guint                 struck;
	gdouble               force;
} Street;

static void
on_off (LrgHeadwearComponent *self,
        LrgEntity3D          *thing,
        gpointer              data)
{
	g_assert_true (LRG_IS_ENTITY3D (thing));
	((Street *) data)->off++;
}

static void
on_struck (LrgHeadwearComponent *self,
           gdouble               force,
           gdouble               dazes,
           gboolean              was_worn,
           gpointer              data)
{
	((Street *) data)->struck++;
	((Street *) data)->force = force;
}

/* @wears: for the component; @file_wears: a part of the person's own file, nullable */
static void
open_street (Street      *s,
             const gchar *style,
             const gchar *wears,
             const gchar *file_wears,
             gboolean     has_component)
{
	g_autofree gchar *people = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", NULL);
	g_autofree gchar *full = g_canonicalize_filename (people, NULL);
	g_autofree gchar *path = NULL, *text = NULL, *own = NULL;
	g_autoptr(GError) error = NULL;

	memset (s, 0, sizeof *s);
	s->folder = g_dir_make_tmp ("lrg-headwear-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (s->folder, "p.person.yaml", NULL);
	own = file_wears != NULL ? g_strdup_printf ("  - {name: hat, wear: \"%s\", on: head}\n", file_wears) : g_strdup ("");
	text = g_strdup_printf ("version: 1\nname: P\nrig: %s/person.rig.yaml\nparts:\n"
	                        "  - {name: head, mesh: %s/alex-head.mesh.yaml, bones: neck head}\n%s"
	                        "  - {name: hair, groom: \"style:%s\", on: head, levels: [1, 0.4, 0]}\n", full, full, own, style);
	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);

	lrg_substance_parts_set (lrg_substance_parts_get_default (), "strands", LRG_SUBSTANCE_SWITCH_ON);
	s->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (s->world);
	{
		LrgEntity3D            *floor = lrg_entity3d_new_with_name ("Floor");
		LrgColliderComponent3D *box = lrg_collider_component3d_new_box (20.0f, 0.5f, 20.0f);

		lrg_entity3d_add_component (floor, LRG_COMPONENT (box));
		lrg_entity3d_add_component (floor, LRG_COMPONENT (lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_STATIC)));
		lrg_entity3d_set_position_xyz (floor, 0.0f, -0.5f, 0.0f);
		lrg_world3d_add_entity (s->world, floor);
		g_object_unref (floor);
	}
	s->who = lrg_entity3d_new_with_name ("Robin");
	s->person = lrg_person_component_new (path);
	g_object_set (s->person, "wait", TRUE, NULL);
	lrg_entity3d_add_component (s->who, LRG_COMPONENT (s->person));
	if (has_component)
	{
		s->worn = lrg_headwear_component_new (wears);
		lrg_entity3d_add_component (s->who, LRG_COMPONENT (s->worn));
		g_signal_connect (s->worn, "came-off", G_CALLBACK (on_off), s);
		g_signal_connect (s->worn, "struck", G_CALLBACK (on_struck), s);
	}
	lrg_world3d_add_entity (s->world, s->who);
}

static void
close_street (Street *s)
{
	g_autofree gchar *path = g_build_filename (s->folder, "p.person.yaml", NULL);

	g_clear_object (&s->who);
	g_clear_object (&s->world);
	g_unlink (path);
	g_rmdir (s->folder);
	g_free (s->folder);
}

static void
run (Street  *s,
     gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (s->world, 1.0f / 60.0f);
}

static void
turn_to (Street *s,
         gfloat  yaw)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       q[4];

	lrg_math3d_quat_from_axis_angle (up, yaw, q);
	lrg_entity3d_set_rotation (s->who, q);
}

/* the hair of their head, in the space it grew in */
static LrgGroomMotion *
hair_of (Street *s)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (s->who);
	guint                i;

	for (i = 0; i < children->len; i++)
	{
		LrgComponent *fur = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

		if (fur != NULL && lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur)) != NULL)
			return lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur));
	}
	return NULL;
}

static const LrgMeshData *
worn_mesh (Street *s)
{
	LrgPerson *person = lrg_person_component_get_person (s->person);
	guint      i;

	for (i = 0; person != NULL && i < lrg_person_get_n_parts (person); i++)
		if (lrg_person_get_part_headwear (person, i) != NULL)
			return lrg_person_get_part_mesh (person, i, 0);
	return NULL;
}

/* how many of all hairs go through what is worn, as they are drawn now */
static guint
count_through (Street        *s,
               const Through *t,
               guint         *out_n)
{
	LrgGroomMotion         *motion = hair_of (s);
	LrgGroomCoat           *coat = lrg_groom_motion_get_coat (motion);
	g_autoptr(LrgMeshData)  mesh = lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_SIMPLE);
	const gfloat           *p;
	const gfloat           *uv;
	guint                   n = lrg_groom_coat_get_n_strands (coat, 0), rows, i, j, through = 0;
	const guint             vertices = lrg_mesh_data_get_n_vertices (mesh);

	g_assert_true (lrg_groom_motion_move_mesh (motion, mesh, LRG_GROOM_DETAIL_SIMPLE, 1.0f));
	p = lrg_mesh_data_get_positions (mesh, NULL);
	uv = lrg_mesh_data_get_uvs (mesh, NULL);
	(void) uv;
	/* a flat strip for each: two vertices a row */
	n = MIN (n, vertices);
	rows = vertices / 2 / MAX (n, 1);
	if (rows < 2)
	{
		/* the simple detail draws fewer of them */
		for (rows = 1; 2 * (rows + 1) < vertices && uv[2 * 2 * rows] > uv[2 * 2 * (rows - 1)]; rows++)
			;
		n = vertices / 2 / rows;
	}
	*out_n = n;
	for (i = 0; i < n; i++)
		for (j = 1; j < rows; j++)
		{
			const gfloat *a = p + 3 * (gsize) (2 * (i * rows + j - 1)), *b = p + 3 * (gsize) (2 * (i * rows + j));
			gfloat        x[3], y[3];
			guint         k;

			for (k = 0; k < 3; k++)
			{
				x[k] = 0.5f * (a[k] + a[k + 3]);
				y[k] = 0.5f * (b[k] + b[k + 3]);
			}
			if (through_goes (t, x, y))
			{
				through++;
				break;
			}
		}
	return through;
}

/* Hair of three kinds under a cap, a helmet and a hood: the head turns by 70 degrees and back,
 * in wind.  At no time more than 5 of 1000 hairs go through what is worn. */
static void
test_swings_under (void)
{
	static const gchar *const styles[] = { "long", "curls", "ponytail" }, *const names[] = { "hat:cap", "hat:motorcycle-helmet", "hat:hood" };
	g_autoptr(GString)        wrong = g_string_new (NULL);
	guint                     i, k, f;

	for (i = 0; i < G_N_ELEMENTS (styles); i++)
		for (k = 0; k < G_N_ELEMENTS (names); k++)
		{
			Street  s;
			Through t;
			guint   worst = 0, first = 0, n = 1;

			open_street (&s, styles[i], NULL, names[k], FALSE);
			run (&s, 0.5);
			g_assert_nonnull (worn_mesh (&s));
			g_assert_nonnull (hair_of (&s));
			through_init (&t, worn_mesh (&s));
			first = count_through (&s, &t, &n);
			g_object_set (s.person, "wind", "-3 0 2", NULL);
			for (f = 0; f < 120; f++)
			{
				const gfloat a = CLAMP ((gfloat) f / 21.0f, 0.0f, 1.0f), b = CLAMP (((gfloat) f - 50.0f) / 21.0f, 0.0f, 1.0f);

				turn_to (&s, 1.22f * (a * a * (3.0f - 2.0f * a) - b * b * (3.0f - 2.0f * b)));
				run (&s, 1.0 / 60.0);
				if (f % 6 == 0)
					worst = MAX (worst, count_through (&s, &t, &n));
			}
			g_test_message ("%-9s %-22s at rest %u, at worst %u of %u hairs through it", styles[i], names[k], first, worst, n);
			if (1000 * worst > 5 * n)
				g_string_append_printf (wrong, "%s, %s: %u of %u\n", styles[i], names[k], worst, n);
			through_clear (&t);
			close_street (&s);
		}
	if (wrong->len > 0)
		g_error ("%s", wrong->str);
}

/* A breeze of 5 m/s leaves a cap where it is, 20 m/s take it within 2 s, and 4 s later it lies
 * on the floor.  A helmet with a strap stays in 30 m/s, and flies when that is open and it is
 * loose. */
static void
test_wind (void)
{
	Street       s;
	LrgEntity3D *thing;
	gfloat       v[3];
	const gfloat *m;

	open_street (&s, "bob", "hat:cap", NULL, TRUE);
	run (&s, 1.0);
	g_assert_true (lrg_headwear_component_is_worn (s.worn));
	g_assert_null (lrg_headwear_component_get_entity (s.worn));
	g_object_set (s.person, "wind", "-5 0 0", NULL);
	run (&s, 4.0);
	g_assert_true (lrg_headwear_component_is_worn (s.worn));
	g_object_set (s.person, "wind", "-20 0 0", NULL);
	run (&s, 2.0);
	g_assert_false (lrg_headwear_component_is_worn (s.worn));
	g_assert_cmpuint (s.off, ==, 1);
	thing = lrg_headwear_component_get_entity (s.worn);
	g_assert_nonnull (thing);
	g_object_set (s.person, "wind", "0 0 0", NULL);
	run (&s, 4.0);
	m = lrg_entity3d_peek_world_matrix (thing);
	lrg_rigid_body_component_get_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (thing, LRG_TYPE_RIGID_BODY_COMPONENT)), v);
	g_test_message ("the cap lies at %.2f %.2f %.2f and moves with %.3f m/s", m[12], m[13], m[14], sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
	/* down the wind */
	g_assert_cmpfloat (m[12], <, -0.5f);
	g_assert_cmpfloat (m[13], <, 0.2f);
	g_assert_cmpfloat (m[13], >, 0.0f);
	g_assert_cmpfloat (fabsf (v[0]) + fabsf (v[1]) + fabsf (v[2]), <, 0.1f);
	close_street (&s);

	open_street (&s, "bob", "hat:motorcycle-helmet", NULL, TRUE);
	g_object_set (s.person, "wind", "-30 0 0", NULL);
	run (&s, 4.0);
	g_assert_true (lrg_headwear_component_is_worn (s.worn));
	g_object_set (s.worn, "strap", 0.0f, "grip", 0.0f, NULL);
	run (&s, 3.0);
	g_assert_false (lrg_headwear_component_is_worn (s.worn));
	close_street (&s);
}

/* mean m between the guides of two heads of hair */
static gdouble
apart (Street *a,
       Street *b)
{
	guint         n, m, i, k;
	const gfloat *x = lrg_groom_motion_get_shifts (hair_of (a), &n, &m), *y = lrg_groom_motion_get_shifts (hair_of (b), &n, &m);
	gdouble       sum = 0.0;

	for (i = 0; i < n * m; i++)
	{
		gdouble d = 0.0;

		for (k = 0; k < 3; k++)
			d += pow (x[4 * i + k] - y[4 * i + k], 2.0);
		sum += sqrt (d);
	}
	return sum / (n * m);
}

/* Hat hair.  When the hat is taken off the hair is within 6 mm of where it was pressed; nine
 * times its time later it is within 12 mm of that of somebody who never wore one, and nearer to
 * that by half than it was at first. */
static void
test_hat_hair (void)
{
	Street  s, never;
	gfloat  flat;
	gdouble first, last;

	open_street (&never, "bob", "none", NULL, TRUE);
	open_street (&s, "bob", "hat:beanie", NULL, TRUE);
	g_object_set (s.worn, "hat-hair", 1.0f, NULL);
	run (&never, 1.0);
	run (&s, 1.0);
	g_object_get (s.worn, "flat", &flat, NULL);
	g_assert_cmpfloat (flat, ==, 0.0f);
	g_assert_nonnull (lrg_headwear_component_take_off (s.worn, NULL));
	run (&s, 0.1);
	run (&never, 0.1);
	g_object_get (s.worn, "flat", &flat, NULL);
	g_assert_cmpfloat (flat, >, 0.8f);
	first = apart (&s, &never);
	run (&s, 9.0);
	run (&never, 9.0);
	g_object_get (s.worn, "flat", &flat, NULL);
	last = apart (&s, &never);
	g_test_message ("hair is %.1f mm from what it would be without a hat, and %.1f mm later; %.3f of it is flat", 1000.0 * first, 1000.0 * last, flat);
	g_assert_cmpfloat (flat, <, 0.02f);
	g_assert_cmpfloat (first, >, 0.004);
	g_assert_cmpfloat (last, <, 0.012);
	g_assert_cmpfloat (last, <, 0.5 * first);
	/* and on again */
	g_assert_true (lrg_headwear_component_put_on (s.worn));
	run (&s, 0.5);
	g_assert_true (lrg_headwear_component_is_worn (s.worn));
	g_assert_null (lrg_headwear_component_get_entity (s.worn));
	g_assert_false (lrg_headwear_component_put_on (s.worn));
	close_street (&s);
	close_street (&never);
}

static void
throw_ball (Street *s,
            gfloat  mass,
            gfloat  speed)
{
	LrgEntity3D           *ball = lrg_entity3d_new_with_name ("Ball");
	LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	const gfloat           v[3] = { 0.0f, 1.0f, -speed };

	lrg_entity3d_add_component (ball, LRG_COMPONENT (lrg_collider_component3d_new_sphere (0.06f)));
	lrg_rigid_body_component_set_mass (body, mass);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_entity3d_set_position_xyz (ball, 0.0f, 1.66f, 1.0f);
	lrg_world3d_add_entity (s->world, ball);
	lrg_rigid_body_component_set_linear_velocity (body, v);
	g_object_unref (ball);
}

/* A ball of half a kilogram at 7 m/s from the side: it knocks off a cap, and not a helmet with a
 * strap, in which the head gets less than half the force. */
static void
test_knocked (void)
{
	Street      s;
	gdouble     bare;
	LrgHeadBlow blow;
	const gfloat aside[3] = { 0.0f, 0.0f, -1.0f };

	open_street (&s, "bob", "hat:cap", NULL, TRUE);
	run (&s, 0.5);
	throw_ball (&s, 0.5f, 7.0f);
	run (&s, 1.0);
	g_assert_cmpuint (s.struck, ==, 1);
	g_assert_cmpuint (s.off, ==, 1);
	bare = s.force;
	run (&s, 3.0);
	g_assert_cmpfloat (lrg_entity3d_peek_world_matrix (lrg_headwear_component_get_entity (s.worn))[13], <, 0.25f);
	close_street (&s);

	open_street (&s, "bob", "hat:bicycle-helmet", NULL, TRUE);
	run (&s, 0.5);
	throw_ball (&s, 0.5f, 7.0f);
	run (&s, 1.0);
	g_test_message ("%.0f N in a cap, %.0f N in a helmet", bare, s.force);
	g_assert_cmpuint (s.struck, ==, 1);
	g_assert_cmpuint (s.off, ==, 0);
	g_assert_cmpfloat (s.force, <, 0.5 * bare);
	/* the same said by a program */
	lrg_headwear_component_strike (s.worn, aside, 0.5, 7.0, 0.06, &blow);
	g_assert_cmpfloat (blow.force, <, 0.5 * bare);
	g_assert_cmpuint (s.struck, ==, 2);
	close_street (&s);
}

/* What is worn weighs what it weighs, on the head and on the floor. */
static void
test_weighs (void)
{
	Street               s;
	g_autoptr(GPtrArray) children = NULL;
	LrgHeadwear         *one;
	LrgEntity3D         *thing;
	gdouble              mass = 0.0;
	guint                i;

	open_street (&s, "bob", "hat:motorcycle-helmet", NULL, TRUE);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", LRG_SUBSTANCE_SWITCH_ON);
	run (&s, 0.3);
	one = lrg_headwear_component_get_headwear (s.worn);
	g_assert_nonnull (one);
	children = lrg_entity3d_get_children (s.who);
	for (i = 0; i < children->len; i++)
	{
		LrgComponent *weight = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_WEIGHT_COMPONENT);

		if (weight != NULL)
		{
			g_object_get (weight, "mass", &mass, NULL);
			/* where it is */
			g_assert_cmpfloat (lrg_entity3d_peek_world_matrix (g_ptr_array_index (children, i))[13], >, 1.5f);
		}
	}
	g_assert_cmpfloat_with_epsilon (mass, 1.4, 1e-6);
	thing = lrg_headwear_component_take_off (s.worn, NULL);
	run (&s, 0.2);
	g_object_get (lrg_entity3d_get_component (thing, LRG_TYPE_WEIGHT_COMPONENT), "mass", &mass, NULL);
	g_assert_cmpfloat_with_epsilon (mass, 1.4, 1e-6);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", LRG_SUBSTANCE_SWITCH_UNSAID);
	close_street (&s);
}

/* A pistol bullet of 8 g at 360 m/s from the side: through a bare head, and not through a helmet
 * of aramid; and through again when that is off. */
static void
test_shots (void)
{
	Street             s;
	LrgWoundComponent *wound;
	const gfloat       from[3] = { -0.01f, 1.70f, 1.0f }, way[3] = { 0.0f, 0.0f, -1.0f };
	guint              round;

	for (round = 0; round < 3; round++)
	{
		g_autoptr(LrgAnatomy) anatomy = NULL;
		g_autoptr(GArray)     tracks = NULL;
		LrgLoad               load;
		LrgWoundTrack        *first;

		open_street (&s, "bob", round == 0 ? "none" : "hat:combat-helmet", NULL, FALSE);
		wound = lrg_wound_component_new ();
		lrg_entity3d_add_component (s.who, LRG_COMPONENT (wound));
		s.worn = lrg_headwear_component_new (round == 0 ? "none" : "hat:combat-helmet");
		lrg_entity3d_add_component (s.who, LRG_COMPONENT (s.worn));
		run (&s, 0.3);
		if (round == 2)
			g_assert_nonnull (lrg_headwear_component_take_off (s.worn, NULL));
		anatomy = lrg_anatomy_new ();
		(void) lrg_anatomy_fit (anatomy, lrg_person_get_rig (lrg_person_component_get_person (s.person)));
		lrg_load_init_shot (&load, 0.008, 0.009, 360.0);
		tracks = lrg_anatomy_shoot (anatomy, lrg_wound_component_get_outfit (wound), NULL, NULL, 0, from, way, &load);
		g_assert_cmpuint (tracks->len, >, 0);
		first = &g_array_index (tracks, LrgWoundTrack, 0);
		g_test_message ("%s: stopped by %d, %.0f m/s at the skin, %.0f J in the body", round == 0 ? "bare" : round == 1 ? "helmet" : "helmet taken off", first->stopped_by,
		                first->speed_skin, first->energy_body);
		if (round == 1)
			g_assert_cmpfloat (first->energy_body, <, 50.0);
		else
			g_assert_cmpfloat (first->energy_body, >, 200.0);
		close_street (&s);
	}
}

/* A beanie that lies in the rain takes up water. */
static void
test_wet (void)
{
	Street                 s;
	LrgEntity3D           *sky = lrg_entity3d_new_with_name ("Weather"), *thing;
	LrgComponent          *weather, *condition;

	open_street (&s, "bob", "hat:beanie", NULL, TRUE);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_ON);
	weather = g_object_new (LRG_TYPE_CONDITION_WORLD_COMPONENT, "rain", 30.0, "speed", 60.0, NULL);
	lrg_entity3d_add_component (sky, weather);
	lrg_world3d_add_entity (s.world, sky);
	run (&s, 0.3);
	thing = lrg_headwear_component_take_off (s.worn, NULL);
	run (&s, 6.0);
	condition = lrg_entity3d_get_component (thing, LRG_TYPE_CONDITION_COMPONENT);
	g_assert_nonnull (condition);
	{
		LrgCondition *is = lrg_condition_component_get_condition (LRG_CONDITION_COMPONENT (condition));

		g_assert_nonnull (is);
		g_test_message ("after six minutes of rain there is %.3f kg of water in a kg of it", lrg_condition_get (is, LRG_CONDITION_WATER));
		g_assert_cmpfloat (lrg_condition_get (is, LRG_CONDITION_WATER), >, 0.01);
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "soaking", LRG_SUBSTANCE_SWITCH_UNSAID);
	g_object_unref (sky);
	close_street (&s);
}

/* Somebody with nothing on their head and a headwear3d that says so has the hair of somebody
 * without one, to the bit. */
static void
test_nothing (void)
{
	Street        a, b;
	guint         f, n, m;
	const gfloat *x, *y;

	open_street (&a, "long", NULL, NULL, FALSE);
	open_street (&b, "long", "none", NULL, TRUE);
	for (f = 0; f < 90; f++)
	{
		const gfloat yaw = 0.8f * sinf ((gfloat) f * 0.07f);

		turn_to (&a, yaw);
		turn_to (&b, yaw);
		run (&a, 1.0 / 60.0);
		run (&b, 1.0 / 60.0);
	}
	x = lrg_groom_motion_get_shifts (hair_of (&a), &n, &m);
	y = lrg_groom_motion_get_shifts (hair_of (&b), &n, &m);
	g_assert_cmpmem (x, n * m * 4 * sizeof *x, y, n * m * 4 * sizeof *y);
	g_assert_null (lrg_headwear_component_get_headwear (b.worn));
	g_assert_null (lrg_headwear_component_take_off (b.worn, NULL));
	close_street (&a);
	close_street (&b);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/headwear-level/swings-under", test_swings_under);
	g_test_add_func ("/headwear-level/wind", test_wind);
	g_test_add_func ("/headwear-level/hat-hair", test_hat_hair);
	g_test_add_func ("/headwear-level/knocked", test_knocked);
	g_test_add_func ("/headwear-level/weighs", test_weighs);
	g_test_add_func ("/headwear-level/shots", test_shots);
	g_test_add_func ("/headwear-level/wet", test_wet);
	g_test_add_func ("/headwear-level/nothing", test_nothing);
	return g_test_run ();
}
