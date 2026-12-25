/* test-failure-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A host and its guests: the same marks for all, for who comes late and for who missed
 * something; and messages that make no sense.
 */

#include <math.h>
#include <string.h>

#include <libregnum.h>

typedef struct
{
	LrgWorld3D    *world;
	LrgFailureNet *net;
} Side;

static const gchar *const names[3] = { "Wall", "Barrel", "Pane" };

static void
open_side (Side     *side,
           gboolean  host)
{
	static const gchar *const made[3] = { "plaster 12 mm, brick, plaster 12 mm", "mild-steel 1 mm", "window-glass" };
	guint i;

	side->world = lrg_world3d_new ();
	{
		g_autoptr(LrgFailureSettings) on = lrg_failure_settings_new ();

		lrg_failure_settings_set_all (on, LRG_FAILURE_SWITCH_ON);
		lrg_failure_settings_set_level (side->world, on);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (side->world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
	}
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgEntity3D)              thing = lrg_entity3d_new_with_name (names[i]);
		g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new (made[i]);
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (i == 1 ? LRG_PRIMITIVE_CYLINDER : LRG_PRIMITIVE_CUBE);
		const gfloat                        at[3] = { 3.0f * (gfloat) i, 0.0f, 0.0f };

		if (i == 1)
			g_object_set (looks, "radius", 0.3f, "height", 0.9f, NULL);
		else
			lrg_mesh_renderer_component_set_size (looks, 1.5f, 1.5f, i == 0 ? 0.15f : 0.004f);
		lrg_entity3d_set_position (thing, at);
		lrg_entity3d_add_component (thing, LRG_COMPONENT (looks));
		lrg_entity3d_add_component (thing, LRG_COMPONENT (panel));
		lrg_world3d_add_entity (side->world, thing);
	}
	side->net = lrg_failure_net_new (side->world, host);
	lrg_world3d_step (side->world, 1.0f / 60.0f);
}

static void
close_side (Side *side)
{
	g_object_unref (side->net);
	g_object_unref (side->world);
}

static LrgFailureComponent *
thing (Side  *side,
       guint  i)
{
	return LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (side->world, names[i]), LRG_TYPE_FAILURE_COMPONENT));
}

static gboolean
shoot (Side           *side,
       guint           i,
       guint64         seed,
       LrgFailureMark *mark)
{
	const gfloat at[3] = { 3.0f * (gfloat) i + 0.02f * (gfloat) (seed % 7u), 0.03f * (gfloat) (seed % 5u), i == 1 ? 0.3f : i == 0 ? 0.075f : 0.002f };
	const gfloat way[3] = { 0.05f, 0.0f, -1.0f };
	LrgLoad      load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 360.0, 1e8);
	load.seed = seed;
	return lrg_failure_component_strike (thing (side, i), &load, at, way, mark);
}

static GBytes *
state_of (Side  *side,
          guint  i)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_failure_component_get_sheet (thing (side, i))), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
assert_same (Side *a,
             Side *b)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(GBytes) one = state_of (a, i);
		g_autoptr(GBytes) two = state_of (b, i);

		if (!g_bytes_equal (one, two))
			g_error ("%s is not the same: %u and %u scars", names[i], lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (thing (a, i))),
			         lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (thing (b, i))));
	}
}

static void
test_same (void)
{
	Side              host;
	Side              guest;
	Side              late;
	g_autoptr(GBytes) first = NULL;
	g_autoptr(GBytes) second = NULL;
	g_autoptr(GBytes) third = NULL;
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GError) error = NULL;
	LrgFailureMark    mark;
	guint             i;

	open_side (&host, TRUE);
	open_side (&guest, FALSE);
	g_assert_true (lrg_failure_net_is_host (host.net));
	g_assert_null (lrg_failure_net_take_events (host.net));
	g_assert_true (lrg_failure_net_needs_state (guest.net));
	state = lrg_failure_net_make_state (host.net);
	g_assert_true (lrg_failure_net_apply (guest.net, state, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_failure_net_needs_state (guest.net));

	/* what a guest shoots at tells it how the bullet fares and leaves nothing */
	g_assert_true (shoot (&guest, 1, 3, &mark));
	g_assert_true (mark.through);
	g_assert_cmpuint (lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (thing (&guest, 1))), ==, 0);

	for (i = 0; i < 12; i++)
		(void) shoot (&host, i % 2u, i, NULL);
	first = lrg_failure_net_take_events (host.net);
	g_assert_nonnull (first);
	g_assert_null (lrg_failure_net_take_events (host.net));
	g_assert_true (lrg_failure_net_apply (guest.net, first, &error));
	g_assert_no_error (error);
	assert_same (&host, &guest);
	/* twice the same is once */
	g_assert_true (lrg_failure_net_apply (guest.net, first, &error));
	assert_same (&host, &guest);
	/* pieces fly there too */
	g_assert_cmpuint (lrg_failure_component_get_n_pieces (thing (&guest, 0)), >, 0);

	/* one who comes in the middle */
	open_side (&late, FALSE);
	g_clear_pointer (&state, g_bytes_unref);
	state = lrg_failure_net_make_state (host.net);
	g_assert_true (lrg_failure_net_apply (late.net, state, &error));
	assert_same (&host, &late);

	/* a message is lost: the guest knows it, and a state sets it right */
	(void) shoot (&host, 2, 1, NULL);
	second = lrg_failure_net_take_events (host.net);
	(void) shoot (&host, 0, 20, NULL);
	third = lrg_failure_net_take_events (host.net);
	g_assert_true (lrg_failure_net_apply (guest.net, third, &error));
	g_assert_true (lrg_failure_net_needs_state (guest.net));
	g_assert_true (lrg_failure_net_apply (late.net, second, &error));
	g_assert_true (lrg_failure_net_apply (late.net, third, &error));
	g_assert_false (lrg_failure_net_needs_state (late.net));
	assert_same (&host, &late);
	g_clear_pointer (&state, g_bytes_unref);
	state = lrg_failure_net_make_state (host.net);
	g_assert_true (lrg_failure_net_apply (guest.net, state, &error));
	g_assert_false (lrg_failure_net_needs_state (guest.net));
	assert_same (&host, &guest);
	for (i = 0; i < 3; i++)
	{
		lrg_world3d_step (guest.world, 1.0f / 60.0f);
		lrg_world3d_step (late.world, 1.0f / 60.0f);
	}
	close_side (&late);
	close_side (&guest);
	close_side (&host);
}

/* Cut short, turned about, noise: nothing changes, or something that makes sense does. */
static void
test_nonsense (void)
{
	Side              host;
	Side              guest;
	g_autoptr(GBytes) events = NULL;
	g_autoptr(GBytes) state = NULL;
	guint             round;
	guint             k;
	guint             taken = 0;

	open_side (&host, TRUE);
	open_side (&guest, FALSE);
	for (k = 0; k < 6; k++)
		(void) shoot (&host, k % 3u, k, NULL);
	events = lrg_failure_net_take_events (host.net);
	state = lrg_failure_net_make_state (host.net);
	for (round = 0; round < 3000; round++)
	{
		GBytes            *from = (round & 1u) ? events : state;
		gsize              size;
		g_autofree guint8 *data = g_memdup2 (g_bytes_get_data (from, &size), g_bytes_get_size (from));
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(GError)  error = NULL;

		if (round % 3u == 0)
			size = (gsize) g_test_rand_int_range (0, (gint) size);
		else
			for (k = 0; k < 1u + round % 5u; k++)
				data[g_test_rand_int_range (0, (gint) size)] = (guint8) g_test_rand_int_range (0, 256);
		bytes = g_bytes_new (data, size);
		if (lrg_failure_net_apply (guest.net, bytes, &error))
			taken++;
		else
			g_assert_nonnull (error);
		if (round % 100u == 0)
			lrg_world3d_step (guest.world, 1.0f / 60.0f);
	}
	g_test_message ("%u of %u made sense", taken, round);
	/* and it is still one that can be set right: a new one, for numbers may be anything */
	{
		Side again;

		open_side (&again, FALSE);
		g_assert_true (lrg_failure_net_apply (again.net, state, NULL));
		assert_same (&host, &again);
		close_side (&again);
	}
	close_side (&guest);
	close_side (&host);
}

/* A game that is saved in the middle has its scars again. */
static void
test_saved (void)
{
	Side                      host;
	Side                      again;
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	open_side (&host, TRUE);
	open_side (&again, TRUE);
	for (i = 0; i < 9; i++)
		(void) shoot (&host, i % 3u, i, NULL);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_world3d_get_destruction (host.world)), out);
	bytes = lrg_state_buffer_to_bytes (out);
	in = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_world3d_get_destruction (again.world)), in, &error));
	g_assert_no_error (error);
	assert_same (&host, &again);
	/* and goes on the same */
	(void) shoot (&host, 0, 77, NULL);
	(void) shoot (&again, 0, 77, NULL);
	assert_same (&host, &again);
	close_side (&again);
	close_side (&host);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/failure-net/same", test_same);
	g_test_add_func ("/failure-net/nonsense", test_nonsense);
	g_test_add_func ("/failure-net/saved", test_saved);
	return g_test_run ();
}
