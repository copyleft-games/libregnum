/* test-ai-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blackboards, behaviour trees and logic machines saved and loaded in the middle of what
 * they are about: what was loaded goes on as if it had never stopped, and what is damaged
 * changes nothing.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define DT (1.0f / 30.0f)

/* All kinds of nodes that keep something between two ticks. */
static const gchar tree_text[] =
	"version: 1\n"
	"root:\n"
	"  type: parallel\n"
	"  id: top\n"
	"  policy: all\n"
	"  children:\n"
	"  - type: succeeder\n"
	"    child:\n"
	"      type: cooldown\n"
	"      seconds: 0.5\n"
	"      child:\n"
	"        type: sequence\n"
	"        children:\n"
	"        - {type: wait, duration: 0.21}\n"
	"        - {type: action, action: test_state_count}\n"
	"        - {type: wait, duration: 0.13}\n"
	"  - type: repeater\n"
	"    count: 0\n"
	"    child:\n"
	"      type: selector\n"
	"      children:\n"
	"      - type: time_limit\n"
	"        seconds: 0.4\n"
	"        child: {type: wait, duration: 5}\n"
	"      - type: inverter\n"
	"        child: {type: check, key: count, op: gt, value: 3}\n"
	"      - {type: set, key: mood, value: tired}\n";

static const gchar machine_text[] =
	"version: 1\n"
	"initial: patrol\n"
	"transitions:\n"
	"- {to: dead, event: die}\n"
	"states:\n"
	"- name: patrol\n"
	"  transitions:\n"
	"  - {to: combat, after: 0.3, do: [{action: test_state_count}]}\n"
	"- name: combat\n"
	"  initial: approach\n"
	"  enter: [{event: cry}]\n"
	"  exit: [{set: mood, value: calm}]\n"
	"  transitions:\n"
	"  - {to: patrol, after: 1.1}\n"
	"  states:\n"
	"  - name: approach\n"
	"    transitions: [{to: attack, event: cry, after: 0.02}, {to: attack, after: 0.2}]\n"
	"  - name: attack\n"
	"    transitions: [{to: approach, after: 0.25}]\n"
	"- name: dead\n";

static LrgBTStatus
count (LrgBlackboard *blackboard,
       gfloat         delta,
       GVariant      *params,
       gpointer       data)
{
	(void) delta;
	(void) params;
	(void) data;
	lrg_blackboard_set_int (blackboard, "count", lrg_blackboard_get_int (blackboard, "count", 0) + 1);
	return LRG_BT_STATUS_SUCCESS;
}

static GBytes *
save (gpointer object)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (object), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (gpointer   object,
      GBytes    *bytes,
      GError   **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (object), buffer, error);
}

static void
assert_same (gpointer a,
             gpointer b)
{
	g_autoptr(GBytes) one = save (a);
	g_autoptr(GBytes) other = save (b);

	g_assert_true (g_bytes_equal (one, other));
}

/* Every cut and many altered bits: what is refused changes nothing.  Gives how many of the
 * altered ones were let in. */
static guint
try_damaged (gpointer  object,
             GBytes   *good)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (43);
	const guint8    *data;
	gsize            length;
	guint            let_in = 0;
	guint            i;

	data = g_bytes_get_data (good, &length);
	for (i = 0; i < length + 2000; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (data, length);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GBytes)  had = save (object);
		g_autoptr(GError)  error = NULL;

		if (i >= length)
			copy[g_rand_int_range (rand, 0, (gint32) length)] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
		bad = g_bytes_new (copy, MIN (i, length));
		if (load (object, bad, &error))
		{
			g_assert_cmpuint (i, >=, length);
			let_in++;
		}
		else
		{
			g_autoptr(GBytes) has = save (object);

			g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
			g_assert_true (g_bytes_equal (had, has));
		}
	}
	return let_in;
}

static void
test_blackboard (void)
{
	g_autoptr(LrgBlackboard) a = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) b = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) other = lrg_blackboard_new ();
	g_autoptr(GObject)       thing = g_object_new (G_TYPE_OBJECT, NULL);
	g_autoptr(GBytes)        state = NULL;

	lrg_blackboard_set_int (a, "int", -7);
	lrg_blackboard_set_float (a, "float", 0.1f);
	lrg_blackboard_set_bool (a, "bool", TRUE);
	lrg_blackboard_set_string (a, "text", "h\303\266ren");
	lrg_blackboard_set_string (a, "none", NULL);
	lrg_blackboard_set_object (a, "object", thing);
	/* the other way round, and with more: the order of coming in is not in the state */
	lrg_blackboard_set_int (b, "gone", 1);
	lrg_blackboard_set_int (b, "text", 1);
	lrg_blackboard_set_object (b, "mine", thing);
	lrg_blackboard_set_pointer (b, "pointer", a, NULL);
	state = save (a);
	g_assert_true (load (b, state, NULL));
	assert_same (a, b);
	g_assert_cmpint (lrg_blackboard_get_int (b, "int", 0), ==, -7);
	g_assert_true (lrg_blackboard_get_float (b, "float", 0.0f) == 0.1f);
	g_assert_true (lrg_blackboard_get_bool (b, "bool", FALSE));
	g_assert_cmpstr (lrg_blackboard_get_string (b, "text"), ==, "h\303\266ren");
	g_assert_true (lrg_blackboard_has_key (b, "none"));
	g_assert_null (lrg_blackboard_get_string (b, "none"));
	g_assert_false (lrg_blackboard_has_key (b, "gone"));
	/* objects are those of whoever is there */
	g_assert_false (lrg_blackboard_has_key (b, "object"));
	g_assert_true (lrg_blackboard_get_object (b, "mine") == thing);
	g_assert_true (lrg_blackboard_get_pointer (b, "pointer") == (gpointer) a);
	(void) try_damaged (other, state);
}

static LrgBtRunner *
make_runner (LrgBlackboard *board)
{
	g_autoptr(LrgBtAsset) asset = NULL;
	g_autoptr(GError)     error = NULL;
	LrgBtRunner          *runner;

	asset = lrg_bt_asset_new_from_data (tree_text, -1, &error);
	g_assert_no_error (error);
	runner = lrg_bt_runner_new (asset, NULL, board, &error);
	g_assert_no_error (error);
	return runner;
}

static void
test_tree (void)
{
	g_autoptr(LrgBlackboard) a = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard) b = lrg_blackboard_new ();
	g_autoptr(LrgBtRunner)   one = make_runner (a);
	g_autoptr(LrgBtRunner)   two = make_runner (b);
	g_autoptr(GBytes)        state = NULL;
	guint                    i;
	guint                    k;

	for (i = 0; i < 200; i++)
	{
		g_autoptr(GBytes) board = save (a);
		g_autofree gchar *shown = NULL;
		g_autofree gchar *shows = NULL;

		g_clear_pointer (&state, g_bytes_unref);
		state = save (one);
		g_assert_true (load (b, board, NULL));
		g_assert_true (load (two, state, NULL));
		assert_same (one, two);
		shown = lrg_bt_runner_dup_debug_state (one);
		shows = lrg_bt_runner_dup_debug_state (two);
		g_assert_cmpstr (shown, ==, shows);
		for (k = 0; k < 4; k++)
			lrg_bt_runner_tick (two, DT);
		for (k = 0; k < 4; k++)
			lrg_bt_runner_tick (one, DT);
		assert_same (one, two);
		assert_same (a, b);
	}
	/* all of it was reached */
	g_assert_cmpint (lrg_blackboard_get_int (a, "count", 0), >, 3);
	g_assert_cmpstr (lrg_blackboard_get_string (a, "mood"), ==, "tired");
	g_assert_cmpuint (try_damaged (two, state), >, 0);
}

/* A tree without a runner, and the state of another tree. */
static void
test_plain_tree (void)
{
	g_autoptr(LrgBTWait)       wait = lrg_bt_wait_new (1.0f);
	g_autoptr(LrgBTWait)       again = lrg_bt_wait_new (1.0f);
	g_autoptr(LrgBTInverter)   other = lrg_bt_inverter_new (LRG_BT_NODE (again));
	g_autoptr(LrgBehaviorTree) one = lrg_behavior_tree_new_with_root (LRG_BT_NODE (wait));
	g_autoptr(LrgBehaviorTree) two = lrg_behavior_tree_new_with_root (LRG_BT_NODE (other));
	g_autoptr(LrgBehaviorTree) empty = lrg_behavior_tree_new ();
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)          state = NULL;
	g_autoptr(GBytes)          none = NULL;
	g_autoptr(GError)          error = NULL;

	lrg_behavior_tree_tick (one, 0.6f);
	state = save (one);
	none = save (empty);
	g_assert_false (load (two, state, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_assert_false (load (two, none, NULL));
	g_assert_false (load (empty, state, NULL));
	g_assert_true (load (empty, none, NULL));
	g_assert_cmpint (lrg_behavior_tree_tick (one, 0.6f), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_true (load (one, state, NULL));
	g_assert_true (lrg_behavior_tree_is_running (one));
	g_assert_cmpint (lrg_behavior_tree_tick (one, 0.6f), ==, LRG_BT_STATUS_SUCCESS);

	/* node by node, as a game's own composite would */
	lrg_bt_node_tick (LRG_BT_NODE (wait), lrg_behavior_tree_get_blackboard (one), 0.5f);
	lrg_bt_node_save_state (LRG_BT_NODE (wait), buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_bt_node_load_state (LRG_BT_NODE (again), lrg_behavior_tree_get_blackboard (one), buffer));
	g_assert_true (lrg_bt_node_is_running (LRG_BT_NODE (again)));
	g_assert_cmpint (lrg_bt_node_tick (LRG_BT_NODE (again), lrg_behavior_tree_get_blackboard (one), 0.51f), ==, LRG_BT_STATUS_SUCCESS);
}

static LrgLogicMachine *
make_machine (LrgBlackboard *board)
{
	g_autoptr(GError) error = NULL;
	LrgLogicMachine  *machine = lrg_logic_machine_new_from_data (machine_text, -1, &error);

	g_assert_no_error (error);
	if (board != NULL)
	{
		g_assert_true (lrg_logic_machine_start (machine, board, NULL, &error));
		g_assert_no_error (error);
	}
	return machine;
}

static void
test_machine (void)
{
	g_autoptr(LrgBlackboard)   a = lrg_blackboard_new ();
	g_autoptr(LrgBlackboard)   b = lrg_blackboard_new ();
	g_autoptr(LrgLogicMachine) one = make_machine (a);
	g_autoptr(LrgLogicMachine) two = make_machine (b);
	g_autoptr(LrgLogicMachine) idle = make_machine (NULL);
	g_autoptr(GBytes)          state = NULL;
	g_autoptr(GBytes)          stopped = save (idle);
	g_autoptr(GError)          error = NULL;
	guint                      deep = 0;
	guint                      i;
	guint                      k;

	for (i = 0; i < 200; i++)
	{
		g_autoptr(GBytes) board = save (a);
		g_autofree gchar *shown = NULL;
		g_autofree gchar *shows = NULL;

		if (i == 190)
			lrg_logic_machine_send_event (one, "die");
		g_clear_pointer (&state, g_bytes_unref);
		state = save (one);
		g_assert_true (load (b, board, NULL));
		g_assert_true (load (two, state, NULL));
		assert_same (one, two);
		shown = lrg_logic_machine_dup_debug_state (one);
		shows = lrg_logic_machine_dup_debug_state (two);
		g_assert_cmpstr (shown, ==, shows);
		for (k = 0; k < 3; k++)
			lrg_logic_machine_update (two, DT);
		for (k = 0; k < 3; k++)
			lrg_logic_machine_update (one, DT);
		assert_same (one, two);
		assert_same (a, b);
		deep += lrg_logic_machine_is_in_state (one, "combat/attack") ? 1 : 0;
	}
	g_assert_cmpuint (deep, >, 5);
	g_assert_cmpstr (lrg_logic_machine_get_active_state (two), ==, "dead");
	g_assert_cmpstr (lrg_blackboard_get_string (b, "mood"), ==, "calm");
	g_assert_cmpuint (try_damaged (two, state), >, 0);

	/* one that never ran has no blackboard to run on; a stopped state stops */
	g_assert_false (load (idle, state, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED);
	g_assert_false (lrg_logic_machine_is_running (idle));
	g_assert_true (load (two, stopped, NULL));
	g_assert_false (lrg_logic_machine_is_running (two));
}

static LrgAiComponent *
make_ai (void)
{
	g_autoptr(LrgBtAsset)      asset = lrg_bt_asset_new_from_data (tree_text, -1, NULL);
	g_autoptr(LrgLogicMachine) machine = make_machine (NULL);
	LrgAiComponent            *ai = lrg_ai_component_new ();

	g_object_set (ai, "tree", asset, "machine", machine, "tick-interval", 0.05f, NULL);
	return ai;
}

/* Tree, machine and blackboard at once, loaded into one that has not begun, and back to
 * before the beginning: what a machine does on entering is not done twice. */
static void
test_component (void)
{
	g_autoptr(LrgAiComponent) one = make_ai ();
	g_autoptr(LrgAiComponent) two = NULL;
	g_autoptr(LrgAiComponent) bare = lrg_ai_component_new ();
	g_autoptr(GBytes)         fresh = save (one);
	g_autoptr(GBytes)         state = NULL;
	g_autoptr(GBytes)         end = NULL;
	g_autoptr(GBytes)         late = NULL;
	guint                     i;

	for (i = 0; i < 100; i++)
	{
		g_clear_object (&two);
		g_clear_pointer (&state, g_bytes_unref);
		two = make_ai ();
		state = save (one);
		g_assert_true (load (two, state, NULL));
		assert_same (one, two);
		lrg_ai_component_step (one, DT);
		lrg_ai_component_step (two, DT);
		assert_same (one, two);
	}
	end = save (one);
	g_assert_true (load (one, fresh, NULL));
	assert_same (one, one);
	for (i = 0; i < 100; i++)
		lrg_ai_component_step (one, DT);
	late = save (one);
	g_assert_true (g_bytes_equal (end, late));
	g_assert_false (load (bare, end, NULL));
	g_assert_cmpuint (try_damaged (two, end), >, 0);
}

/* What a machine was told before its first step is of the state, and damage leaves it. */
static void
test_told_before (void)
{
	g_autoptr(LrgAiComponent) one = make_ai ();
	g_autoptr(LrgAiComponent) two = make_ai ();
	g_autoptr(GBytes)         state = NULL;
	g_autoptr(GBytes)         again = NULL;
	guint                     i;

	lrg_logic_machine_send_event (lrg_ai_component_get_machine (one), "die");
	state = save (one);
	g_assert_true (load (two, state, NULL));
	again = save (two);
	g_assert_true (g_bytes_equal (state, again));
	g_assert_cmpuint (try_damaged (one, state), >, 0);
	g_assert_true (load (one, state, NULL));
	for (i = 0; i < 4; i++)
	{
		lrg_ai_component_step (one, DT);
		lrg_ai_component_step (two, DT);
		assert_same (one, two);
	}
	g_assert_true (lrg_logic_machine_is_in_state (lrg_ai_component_get_machine (two), "dead"));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_bt_register_action ("test_state_count", count, NULL, NULL);
	g_test_add_func ("/ai-state/blackboard", test_blackboard);
	g_test_add_func ("/ai-state/tree", test_tree);
	g_test_add_func ("/ai-state/plain-tree", test_plain_tree);
	g_test_add_func ("/ai-state/machine", test_machine);
	g_test_add_func ("/ai-state/component", test_component);
	g_test_add_func ("/ai-state/told-before", test_told_before);
	return g_test_run ();
}
