/* test-machine-operator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * machine-operator3d with the bulldozer and the excavator of data/vehicles: how deep they
 * get and where the earth goes, what they cannot do, and saving.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D                  *world;
	LrgGround                   *ground;
	LrgMachineOperatorComponent *operates;
	guint                        good, bad;
} Site;

/* the prefab without its meshes, which nobody sees here; g_unlink() and free it */
static gchar *
write_bare (const gchar *name)
{
	g_autofree gchar   *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autofree gchar   *text = NULL;
	g_autoptr(GString)  out = g_string_new (NULL);
	g_autoptr(GError)   error = NULL;
	g_auto(GStrv)       lines = NULL;
	gchar              *bare = NULL;
	gint                fd, i;

	g_assert_true (g_file_get_contents (path, &text, NULL, &error));
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (out, "%s\n", lines[i]);
	fd = g_file_open_tmp ("lrg-machine-XXXXXX.rprefab", &bare, &error);
	g_assert_no_error (error);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (bare, out->str, -1, NULL));
	return bare;
}


static void
finished (LrgMachineOperatorComponent *operates,
          gboolean                     good,
          Site                        *site)
{
	(void) operates;
	if (good)
		site->good++;
	else
		site->bad++;
}

/* @x, @z, @yaw: where the machine stands; it works from A to B */
static void
open_site (Site        *site,
           const gchar *name,
           gdouble      x,
           gdouble      z,
           gdouble      yaw,
           const gchar *a,
           const gchar *b,
           const gchar *props)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *bare = write_bare (name);
	g_autofree gchar             *text = NULL;

	text = g_strdup_printf ("type: level\nname: site\nnodes:\n"
	                        "  - name: Field\n    guid: a3000000-0000-4000-8000-000000000001\n    components:\n"
	                        "      - {type: ground3d, props: {size-x: 50, size-z: 50, soil: loam, depth: 3.0}}\n"
	                        "  - name: A\n    transform: {location: [%s]}\n"
	                        "  - name: B\n    guid: a3000000-0000-4000-8000-000000000003\n    transform: {location: [%s]}\n"
	                        "  - name: Machine\n    guid: a3000000-0000-4000-8000-000000000002\n    transform: {location: [%g, 0, %g], rotation: [0, %g, 0]}\n"
	                        "    prefab: {source: %s, storage: reference, overrides: [components/+machine-operator3d]}\n"
	                        "    components:\n      - {type: machine-operator3d, props: {from: A, to: a3000000-0000-4000-8000-000000000003, %s}}\n",
	                        a, b, x, z, yaw, bare, props);
	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	memset (site, 0, sizeof *site);
	site->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (site->world);
	g_assert_true (lrg_level_instantiate_3d (level, site->world, NULL, &error));
	g_assert_no_error (error);
	(void) g_unlink (bare);
	site->operates = (LrgMachineOperatorComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (site->world, "Machine"), LRG_TYPE_MACHINE_OPERATOR_COMPONENT);
	g_assert_nonnull (site->operates);
	g_signal_connect (site->operates, "finished", G_CALLBACK (finished), site);
	lrg_world3d_step (site->world, STEP);
	site->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (site->world, "Field"), LRG_TYPE_GROUND_COMPONENT)));
	g_assert_nonnull (site->ground);
}

static LrgMachineWork
get_work (Site *site)
{
	LrgMachineWork out;

	g_object_get (site->operates, "work", &out, NULL);
	return out;
}

static guint
play_until_done (Site    *site,
                 gdouble  most)
{
	guint i;

	for (i = 0; i < (guint) (60.0 * most) && site->good + site->bad == 0; i++)
		lrg_world3d_step (site->world, STEP);
	return i / 60u;
}

static gdouble
find_high (Site    *site,
           gdouble  x,
           gdouble  z,
           gdouble  around,
           gdouble  sign)
{
	gdouble out = -1e9, a, b;

	for (a = -around; a <= around; a += 0.1)
		for (b = -around; b <= around; b += 0.1)
			out = MAX (out, sign * lrg_ground_get_height (site->ground, x + a, z + b));
	return sign * out;
}

/* ahead along x, and the same the other way round and aslant */
static void
test_push (void)
{
	static const struct { gdouble x, z, yaw; const gchar *a, *b; gdouble ax, az, bx, bz; } cases[] = {
		{ 0.0, 0.0, 0.0, "3.4, 0, 0", "12, 0, 0", 3.4, 0.0, 12.0, 0.0 },
		{ 0.0, 0.6, 2.6, "-2.9, 0, -1.7", "-10.3, 0, -6.2", -2.9, -1.7, -10.3, -6.2 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		Site    site;
		gfloat  reached;
		guint   seconds, done;
		gdouble slot, heap;

		open_site (&site, "bulldozer", cases[i].x, cases[i].z, cases[i].yaw, cases[i].a, cases[i].b, "job: push, depth: 0.3");
		seconds = play_until_done (&site, 180.0);
		g_object_get (site.operates, "done", &done, "reached", &reached, NULL);
		slot = -find_high (&site, 0.5 * (cases[i].ax + cases[i].bx), 0.5 * (cases[i].az + cases[i].bz), 0.4, -1.0);
		heap = find_high (&site, cases[i].bx, cases[i].bz, 2.5, 1.0);
		g_test_message ("push %u: %u passes in %u s, %.2f m deep, slot %.2f m, heap %.2f m", i, done, seconds, (gdouble) reached, slot, heap);
		g_assert_cmpuint (site.good, ==, 1);
		g_assert_cmpfloat ((gdouble) reached, >=, 0.3);
		g_assert_cmpfloat (slot, >, 0.2);
		g_assert_cmpfloat (heap, >, 0.5);
		g_assert_true (lrg_ground_balances (site.ground));
		g_object_unref (site.world);
	}
}

/* a trench across a road, and the gravel that was brought for it */
static void
test_fill (void)
{
	Site    site;
	guint   seconds, i;
	guint   done;
	gdouble a, b, left, deep;
	gdouble masses[LRG_GROUND_SOILS];

	open_site (&site, "bulldozer", 0.0, 0.0, 0.0, "3.2, 0, 0", "10.5, 0, 0", "job: rest");
	for (a = 9.4; a <= 11.6; a += 0.2)
		for (b = -3.4; b <= 3.4; b += 0.2)
			(void) lrg_ground_dig (site.ground, a, b, 0.25, -0.7, masses);
	for (i = 0; i < 8; i++)
		(void) lrg_ground_pour (site.ground, 5.6 + 0.4 * (i % 4), i < 4 ? -0.8 : 0.8, 1.0, 0, 2100.0);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (site.world, STEP);
	deep = -lrg_ground_get_height (site.ground, 10.5, 0.0);
	g_assert_cmpfloat (deep, >, 0.5);
	g_object_set (site.operates, "job", LRG_MACHINE_JOB_FILL, NULL);
	seconds = play_until_done (&site, 240.0);
	g_object_get (site.operates, "done", &done, NULL);
	left = 0.0;
	for (b = -1.2; b <= 1.2; b += 0.2)
		left = MAX (left, -lrg_ground_get_height (site.ground, 10.5, b));
	g_test_message ("fill: %u passes in %u s, from %.2f m deep to %.2f m", done, seconds, deep, left);
	g_assert_cmpuint (site.good, ==, 1);
	g_assert_cmpfloat (left, <, 0.25);
	g_assert_true (lrg_ground_balances (site.ground));
	/* there is no hole any more */
	site.good = 0;
	g_object_set (site.operates, "job", LRG_MACHINE_JOB_REST, NULL);
	lrg_world3d_step (site.world, STEP);
	g_object_set (site.operates, "job", LRG_MACHINE_JOB_FILL, NULL);
	(void) play_until_done (&site, 1.0);
	g_assert_cmpuint (site.bad, ==, 1);
	g_object_unref (site.world);
}

/* a hole to one side and a heap to the other */
static void
test_dig (void)
{
	static const struct { gdouble yaw; const gchar *a, *b; gdouble ax, az, bx, bz; } cases[] = {
		{ 0.0, "5.6, 0, 0", "0.8, 0, -6.6", 5.6, 0.0, 0.8, -6.6 },
		{ 1.0, "2.0, 0, 5.4", "-6.4, 0, 1.4", 2.0, 5.4, -6.4, 1.4 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		Site    site;
		gfloat  reached;
		guint   seconds, done;
		gdouble hole, heap;

		open_site (&site, "excavator", 0.0, 0.0, cases[i].yaw, cases[i].a, cases[i].b, "job: dig, depth: 0.9");
		seconds = play_until_done (&site, 240.0);
		g_object_get (site.operates, "done", &done, "reached", &reached, NULL);
		hole = -find_high (&site, cases[i].ax, cases[i].az, 1.0, -1.0);
		heap = find_high (&site, cases[i].bx, cases[i].bz, 1.5, 1.0);
		g_test_message ("dig %u: %u buckets in %u s, %.2f m deep, hole %.2f m, heap %.2f m", i, done, seconds, (gdouble) reached, hole, heap);
		g_assert_cmpuint (site.good, ==, 1);
		g_assert_cmpfloat ((gdouble) reached, >=, 0.9);
		g_assert_cmpfloat (heap, >, 0.5);
		g_assert_cmpuint (done, <, 14);
		g_assert_true (lrg_ground_balances (site.ground));
		g_object_unref (site.world);
	}
}

/* what it cannot do it says at once, and lets go */
static void
test_cannot (void)
{
	static const struct { const gchar *name, *a, *b, *props; } cases[] = {
		{ "bulldozer", "3.4, 0, 0", "12, 0, 0", "job: dig" },
		{ "excavator", "3.4, 0, 0", "12, 0, 0", "job: push" },
		{ "bulldozer", "-3.4, 0, 0", "-12, 0, 0", "job: push" },
		{ "bulldozer", "3.4, 0, 0", "90, 0, 0", "job: push" },
		{ "excavator", "15, 0, 0", "0.8, 0, -6.6", "job: dig" },
		{ "excavator", "1, 0, 0", "0.8, 0, -6.6", "job: dig" },
		{ "excavator", "5.6, 0, 0", "0.8, 0, -6.6", "job: dig, from: Nowhere" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		Site site;

		open_site (&site, cases[i].name, 0.0, 0.0, 0.0, cases[i].a, cases[i].b, cases[i].props);
		(void) play_until_done (&site, 2.0);
		g_test_message ("cannot %u: %u", i, site.bad);
		g_assert_cmpuint (site.bad, ==, 1);
		g_assert_cmpint (get_work (&site), ==, LRG_MACHINE_WORK_CANNOT);
		g_object_unref (site.world);
	}
}

/* so often and no more; and somebody's own hands */
static void
test_times (void)
{
	Site    site;
	guint   i, done;
	gdouble off = -1.0;
	gfloat  at[3];

	open_site (&site, "excavator", 0.0, 0.0, 0.0, "5.6, 0, 0", "0.8, 0, -6.6", "job: dig, depth: 3, times: 1");
	(void) play_until_done (&site, 60.0);
	g_object_get (site.operates, "done", &done, NULL);
	g_assert_cmpuint (site.good, ==, 1);
	g_assert_cmpuint (done, ==, 1);
	g_object_set (site.operates, "job", LRG_MACHINE_JOB_REST, NULL);
	lrg_world3d_step (site.world, STEP);
	g_assert_cmpint (get_work (&site), ==, LRG_MACHINE_WORK_RESTS);
	for (i = 0; i < 900; i++)
	{
		off = lrg_machine_operator_component_reach (site.operates, 4.5, 1.5, 4.5, -0.3);
		lrg_world3d_step (site.world, STEP);
	}
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (site.world, "bucket-tool"), at);
	g_test_message ("reach: %.3f m off, at %.2f %.2f %.2f", off, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2]);
	g_assert_cmpfloat (off, >=, 0.0);
	g_assert_cmpfloat (fabs ((gdouble) at[0] - 4.5) + fabs ((gdouble) at[1] - 1.5) + fabs ((gdouble) at[2] - 4.5), <, 0.25);
	g_assert_cmpfloat (lrg_machine_operator_component_reach (site.operates, 30.0, 0.0, 0.0, 0.0), <, 0.0);
	g_object_unref (site.world);

	open_site (&site, "bulldozer", 0.0, 0.0, 0.0, "3.4, 0, 0", "12, 0, 0", "depth: 1");
	g_assert_cmpfloat (lrg_machine_operator_component_reach (site.operates, 3.0, 0.0, 0.0, 0.0), <, 0.0);
	g_assert_cmpint (get_work (&site), ==, LRG_MACHINE_WORK_RESTS);
	g_object_unref (site.world);
}

/* a saved one goes on where it was; what is spoiled is refused */
static void
test_state (void)
{
	Site                         site;
	g_autoptr(LrgStateBuffer)    was = lrg_state_buffer_new (), again = lrg_state_buffer_new ();
	g_autoptr(LrgSaveContext)    context = lrg_save_context_new_for_save (), from = NULL;
	LrgMachineOperatorComponent *other = lrg_machine_operator_component_new ();
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *text = NULL;
	const guint8                *data;
	gsize                        size, i;
	LrgMachineJob                job;
	guint                        good = 0;

	open_site (&site, "bulldozer", 0.0, 0.0, 0.0, "3.4, 0, 0", "12, 0, 0", "job: push, depth: 0.3");
	for (i = 0; i < 1200; i++)
		lrg_world3d_step (site.world, STEP);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (site.operates), was);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), was, &error));
	g_assert_no_error (error);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (other), again);
	g_assert_cmpuint (lrg_state_buffer_checksum (was), ==, lrg_state_buffer_checksum (again));
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (LRG_SAVEABLE (site.operates)), "machine-operator-a3000000"));
	lrg_save_context_begin_section (context, "it");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (site.operates), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_true (lrg_save_context_enter_section (from, "it"));
	g_object_set (other, "job", LRG_MACHINE_JOB_REST, NULL);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (other), from, &error));
	g_object_get (other, "job", &job, NULL);
	g_assert_cmpint (job, ==, LRG_MACHINE_JOB_PUSH);

	data = lrg_state_buffer_get_data (was, &size);
	for (i = 0; i < size; i++)
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, i), odd = NULL;
		g_autofree guint8        *copy = (guint8 *) g_memdup2 (data, size);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), cut, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		copy[i] ^= 0xf0;
		odd = lrg_state_buffer_new_from_data (copy, size);
		good += lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (site.operates), odd, &error) ? 1u : 0u;
		g_clear_error (&error);
		lrg_world3d_step (site.world, STEP);
	}
	g_assert_cmpuint (good, <, size);
	g_object_unref (other);
	g_object_unref (site.world);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/machine-operator/fill", test_fill);
	g_test_add_func ("/machine-operator/push", test_push);
	g_test_add_func ("/machine-operator/dig", test_dig);
	g_test_add_func ("/machine-operator/cannot", test_cannot);
	g_test_add_func ("/machine-operator/times", test_times);
	g_test_add_func ("/machine-operator/state", test_state);
	result = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return result;
}
