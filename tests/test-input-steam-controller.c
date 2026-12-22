/* test-input-steam-controller.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for LrgInputSteamController.  Every test builds a fake sysfs
 * tree (class/input/inputN with name, phys, properties, id/vendor,
 * id/product and an eventN child) and fake event nodes: plain files the
 * test appends struct input_event records to, which the source reads like
 * a real evdev node.  No real /sys or /dev/input is touched.
 *
 * The event codes follow Linux 7.3's hid-steam (see the source file's
 * header comment for the layout per controller kind).
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <libregnum.h>

#ifdef __linux__

#include <string.h>
#include <linux/input.h>

/* ==========================================================================
 * Fixture
 * ========================================================================== */

typedef struct
{
	gchar *root;      /* the temp directory */
	gchar *sysfs;     /* root/sys */
	gchar *dev;       /* root/dev */
} Tree;

static void
tree_init (Tree *tree)
{
	tree->root = g_dir_make_tmp ("lrg-steam-ctl-XXXXXX", NULL);
	g_assert_nonnull (tree->root);
	tree->sysfs = g_build_filename (tree->root, "sys", NULL);
	tree->dev = g_build_filename (tree->root, "dev", NULL);
	g_assert_cmpint (g_mkdir_with_parents (tree->dev, 0755), ==, 0);
	g_assert_cmpint (g_mkdir_with_parents (tree->sysfs, 0755), ==, 0);
}

/* removes a directory tree (only what the test made) */
static void
remove_tree (const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	dir = g_dir_open (path, 0, NULL);
	if (dir != NULL)
	{
		while ((entry = g_dir_read_name (dir)) != NULL)
		{
			g_autofree gchar *child = NULL;

			child = g_build_filename (path, entry, NULL);
			if (g_file_test (child, G_FILE_TEST_IS_DIR) && !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
				remove_tree (child);
			else
				g_unlink (child);
		}
	}
	g_rmdir (path);
}

static void
tree_clear (Tree *tree)
{
	remove_tree (tree->root);
	g_clear_pointer (&tree->root, g_free);
	g_clear_pointer (&tree->sysfs, g_free);
	g_clear_pointer (&tree->dev, g_free);
}

static void
write_file (const gchar *dir,
            const gchar *file,
            const gchar *contents)
{
	g_autofree gchar *path = NULL;

	path = g_build_filename (dir, file, NULL);
	g_assert_true (g_file_set_contents (path, contents, -1, NULL));
}

/*
 * add_device:
 *
 * class/input/@entry with its files and an @event child, and an empty
 * dev/@event node.  @sensors sets INPUT_PROP_ACCELEROMETER in properties.
 * @event_node FALSE leaves the dev node out (a node that will not open).
 */
static void
add_device (Tree        *tree,
            const gchar *entry,
            const gchar *event,
            const gchar *name,
            const gchar *vendor,
            const gchar *product,
            const gchar *phys,
            gboolean     sensors,
            gboolean     event_node)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *id_dir = NULL;
	g_autofree gchar *event_dir = NULL;
	g_autofree gchar *text = NULL;

	dir = g_build_filename (tree->sysfs, "class", "input", entry, NULL);
	id_dir = g_build_filename (dir, "id", NULL);
	event_dir = g_build_filename (dir, event, NULL);
	g_assert_cmpint (g_mkdir_with_parents (id_dir, 0755), ==, 0);
	g_assert_cmpint (g_mkdir_with_parents (event_dir, 0755), ==, 0);

	text = g_strdup_printf ("%s\n", name);
	write_file (dir, "name", text);
	g_clear_pointer (&text, g_free);
	text = g_strdup_printf ("%s\n", phys);
	write_file (dir, "phys", text);
	write_file (dir, "properties", sensors ? "40\n" : "0\n");
	g_clear_pointer (&text, g_free);
	text = g_strdup_printf ("%s\n", vendor);
	write_file (id_dir, "vendor", text);
	g_clear_pointer (&text, g_free);
	text = g_strdup_printf ("%s\n", product);
	write_file (id_dir, "product", text);

	if (event_node)
		write_file (tree->dev, event, "");
}

static void
remove_device (Tree        *tree,
               const gchar *entry,
               const gchar *event)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *node = NULL;

	dir = g_build_filename (tree->sysfs, "class", "input", entry, NULL);
	remove_tree (dir);
	node = g_build_filename (tree->dev, event, NULL);
	g_unlink (node);
}

/* appends one event to dev/@event */
static void
emit (Tree        *tree,
      const gchar *event,
      guint16      type,
      guint16      code,
      gint32       value)
{
	g_autofree gchar *path = NULL;
	struct input_event ev;
	FILE *file;

	memset (&ev, 0, sizeof (ev));
	ev.type = type;
	ev.code = code;
	ev.value = value;

	path = g_build_filename (tree->dev, event, NULL);
	file = fopen (path, "ab");
	g_assert_nonnull (file);
	g_assert_cmpuint (fwrite (&ev, sizeof (ev), 1, file), ==, 1);
	fclose (file);
}

static void
emit_key (Tree *tree, const gchar *event, guint16 code, gint32 value)
{
	emit (tree, event, EV_KEY, code, value);
}

static void
emit_abs (Tree *tree, const gchar *event, guint16 code, gint32 value)
{
	emit (tree, event, EV_ABS, code, value);
}

static void
emit_syn (Tree *tree, const gchar *event)
{
	emit (tree, event, EV_SYN, SYN_REPORT, 0);
}

/* a 2026 pad (wired Ibex) in input20/event20 with its sensors in input21 */
static void
add_pad_2026 (Tree *tree)
{
	add_device (tree, "input20", "event20", "Steam Controller", "28de", "1302",
	            "usb-0000:00:14.0-2/input2", FALSE, TRUE);
	add_device (tree, "input21", "event21", "Steam Controller Motion Sensors", "28de", "1302",
	            "usb-0000:00:14.0-2/input2", TRUE, TRUE);
}

static LrgInputSteamController *
new_source (Tree *tree)
{
	LrgInput *input;

	input = lrg_input_steam_controller_new_with_roots (tree->sysfs, tree->dev);
	/* the tests rescan by hand */
	lrg_input_steam_controller_set_rescan_interval (LRG_INPUT_STEAM_CONTROLLER (input), 0.0);

	return LRG_INPUT_STEAM_CONTROLLER (input);
}

/* ==========================================================================
 * Discovery
 * ========================================================================== */

static void
test_discovery (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	g_autofree gchar *expected_node = NULL;
	guint16 vendor = 0;
	guint16 product = 0;

	tree_init (&tree);

	/* a 2026 pad and its sensors, plus devices this source must ignore: an
	 * Xbox pad, Steam's virtual pad and the Frame's SteamVR device */
	add_pad_2026 (&tree);
	add_device (&tree, "input5", "event5", "Xbox Wireless Controller", "045e", "0b13", "bt", FALSE, TRUE);
	add_device (&tree, "input6", "event6", "Microsoft X-Box 360 pad 0", "28de", "11ff", "", FALSE, TRUE);
	add_device (&tree, "input7", "event7", "Steam Frame Controllers", "28de", "11e0", "", FALSE, TRUE);

	steam = new_source (&tree);
	g_assert_cmpint (lrg_input_steam_controller_get_pad_count (steam), ==, 0);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 1);
	g_assert_cmpint (lrg_input_steam_controller_get_pad_count (steam), ==, 1);

	/* the pad: slot 0, its family, name, ids, node and motion */
	g_assert_true (lrg_input_is_gamepad_available (LRG_INPUT (steam), 0));
	g_assert_false (lrg_input_is_gamepad_available (LRG_INPUT (steam), 1));
	g_assert_cmpint (lrg_input_steam_controller_get_family (steam, 0), ==, LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026);
	g_assert_cmpstr (lrg_input_get_gamepad_name (LRG_INPUT (steam), 0), ==, "Steam Controller");
	g_assert_true (lrg_input_get_gamepad_ids (LRG_INPUT (steam), 0, &vendor, &product));
	g_assert_cmpuint (vendor, ==, 0x28de);
	g_assert_cmpuint (product, ==, 0x1302);
	expected_node = g_build_filename (tree.dev, "event20", NULL);
	g_assert_cmpstr (lrg_input_steam_controller_get_event_node (steam, 0), ==, expected_node);
	g_assert_true (lrg_input_steam_controller_has_motion (steam, 0));

	/* the monitor names it from the source's ids */
	{
		g_autoptr(LrgControllerMonitor) monitor = NULL;

		monitor = lrg_controller_monitor_new (LRG_INPUT (steam), 0);
		lrg_controller_monitor_set_host_family (monitor, LRG_CONTROLLER_FAMILY_UNKNOWN);
		lrg_controller_monitor_poll (monitor);
		g_assert_cmpint (lrg_controller_monitor_get_family (monitor), ==, LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026);
	}

	/* rescanning keeps the pad in its slot, opens nothing twice */
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 1);
	g_assert_cmpstr (lrg_input_steam_controller_get_event_node (steam, 0), ==, expected_node);

	g_clear_object (&steam);
	tree_clear (&tree);
}

static void
test_two_pads_pairing (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	g_autofree gchar *deck_node = NULL;
	gint deck_slot;
	gint i;

	tree_init (&tree);

	/* a Deck and a wireless 2026 pad on the puck; each pair shares a phys.
	 * The Deck's sensors have no phys and pair by name. */
	add_device (&tree, "input30", "event30", "Steam Deck", "28de", "1205", "", FALSE, TRUE);
	add_device (&tree, "input31", "event31", "Steam Deck Motion Sensors", "28de", "1205", "", TRUE, TRUE);
	add_device (&tree, "input40", "event40", "Wireless Steam Controller", "28de", "1304", "usb-puck/input1", FALSE, TRUE);
	add_device (&tree, "input41", "event41", "Steam Controller Motion Sensors", "28de", "1304", "usb-puck/input1", TRUE, TRUE);

	steam = new_source (&tree);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 2);

	/* both families are there, each pad with its own motion device */
	deck_slot = -1;
	for (i = 0; i < 2; i++)
	{
		LrgControllerFamily family;

		family = lrg_input_steam_controller_get_family (steam, i);
		g_assert_true (family == LRG_CONTROLLER_FAMILY_STEAM_DECK ||
		               family == LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026);
		g_assert_true (lrg_input_steam_controller_has_motion (steam, i));
		if (family == LRG_CONTROLLER_FAMILY_STEAM_DECK)
			deck_slot = i;
	}
	g_assert_cmpint (deck_slot, >=, 0);

	/* motion of the puck's pad does not show up on the Deck */
	deck_node = g_build_filename (tree.dev, "event30", NULL);
	g_assert_cmpstr (lrg_input_steam_controller_get_event_node (steam, deck_slot), ==, deck_node);
	emit_abs (&tree, "event41", ABS_RX, 16 * 45);
	emit_syn (&tree, "event41");
	lrg_input_poll (LRG_INPUT (steam));
	{
		LrgControllerMotion motion;

		g_assert_true (lrg_input_steam_controller_get_motion (steam, deck_slot, &motion));
		g_assert_cmpfloat (motion.gyro_x, ==, 0.0f);
		g_assert_true (lrg_input_steam_controller_get_motion (steam, 1 - deck_slot, &motion));
		g_assert_cmpfloat_with_epsilon (motion.gyro_x, 45.0f, 0.001f);
	}

	g_clear_object (&steam);
	tree_clear (&tree);
}

/* ==========================================================================
 * The 2026 pad
 * ========================================================================== */

static void
test_2026_buttons_and_edges (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	LrgInput *input;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	input = LRG_INPUT (steam);
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_available (input, 0));

	/* chunk 1: A, a lower back grip and the quick access button go down */
	emit_key (&tree, "event20", BTN_A, 1);
	emit_key (&tree, "event20", BTN_GRIPL2, 1);
	emit_key (&tree, "event20", BTN_GRIPR, 1);
	emit_key (&tree, "event20", BTN_BASE, 1);
	emit_key (&tree, "event20", BTN_SELECT, 1);
	emit_key (&tree, "event20", BTN_DPAD_LEFT, 1);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);

	g_assert_true (lrg_input_is_gamepad_button_pressed (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_MIDDLE_LEFT));
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_LEFT_FACE_LEFT));
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_UP));
	g_assert_true (lrg_input_steam_controller_is_control_pressed (steam, 0, LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER));
	g_assert_true (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_BACK_RIGHT_UPPER));
	g_assert_false (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER));
	g_assert_true (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_QUICK_ACCESS));

	/* chunk 2: a poll with no events keeps them held, not pressed again */
	lrg_input_poll (input);
	g_assert_false (lrg_input_is_gamepad_button_pressed (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_false (lrg_input_steam_controller_is_control_pressed (steam, 0, LRG_CONTROLLER_CONTROL_QUICK_ACCESS));

	/* chunk 3: released once, then up */
	emit_key (&tree, "event20", BTN_A, 0);
	emit_key (&tree, "event20", BTN_BASE, 0);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_button_released (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
	g_assert_true (lrg_input_steam_controller_is_control_released (steam, 0, LRG_CONTROLLER_CONTROL_QUICK_ACCESS));
	lrg_input_poll (input);
	g_assert_false (lrg_input_is_gamepad_button_released (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));

	/* chunk 4: keys the source does not track are ignored */
	emit_key (&tree, "event20", KEY_A, 1);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_BACK_LEFT_LOWER));

	g_clear_object (&steam);
	tree_clear (&tree);
}

static void
test_2026_sticks_and_triggers (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	LrgInput *input;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	input = LRG_INPUT (steam);
	lrg_input_poll (input);

	/* chunk 1: sticks, with the default 0.1 dead zone rescaled */
	emit_abs (&tree, "event20", ABS_X, 32767);
	emit_abs (&tree, "event20", ABS_Y, -32767);
	emit_abs (&tree, "event20", ABS_RX, 1000);       /* inside the dead zone */
	emit_abs (&tree, "event20", ABS_RY, 16384);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_LEFT_X), 1.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_LEFT_Y), -1.0f, 0.001f);
	g_assert_cmpfloat (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_RIGHT_X), ==, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_RIGHT_Y),
	                                ((16384.0f / 32767.0f) - 0.1f) / 0.9f, 0.001f);

	/* no dead zone: the raw value */
	lrg_input_steam_controller_set_dead_zone (steam, 0.0f);
	g_assert_cmpfloat (lrg_input_steam_controller_get_dead_zone (steam), ==, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_RIGHT_X),
	                                1000.0f / 32767.0f, 0.001f);

	/* chunk 2: triggers, 0..32767 on the HAT2 axes, left on Y */
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_LEFT_TRIGGER), -1.0f, 0.001f);
	emit_abs (&tree, "event20", ABS_HAT2Y, 32767);
	emit_abs (&tree, "event20", ABS_HAT2X, 4000);    /* a light touch: not held */
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_cmpfloat_with_epsilon (lrg_input_steam_controller_get_trigger (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRIGGER),
	                                1.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (lrg_input_steam_controller_get_trigger (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER),
	                                4000.0f / 32767.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_LEFT_TRIGGER), 1.0f, 0.001f);
	g_assert_true (lrg_input_is_gamepad_button_pressed (input, 0, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_2));
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2));
	g_assert_cmpfloat (lrg_input_steam_controller_get_trigger (steam, 0, LRG_CONTROLLER_CONTROL_FACE_SOUTH), ==, 0.0f);

	/* chunk 3: past a quarter it is held; the kernel's full-pull click
	 * holds it too, even with the axis back at rest */
	emit_abs (&tree, "event20", ABS_HAT2X, 16000);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_is_control_pressed (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER));
	emit_abs (&tree, "event20", ABS_HAT2X, 0);
	emit_key (&tree, "event20", BTN_TR2, 1);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2));
	emit_key (&tree, "event20", BTN_TR2, 0);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_button_released (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2));

	g_clear_object (&steam);
	tree_clear (&tree);
}

static void
test_2026_trackpads (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	gfloat x = 9.0f;
	gfloat y = 9.0f;
	gboolean touched = TRUE;
	gboolean clicked = TRUE;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	lrg_input_poll (LRG_INPUT (steam));

	/* chunk 1: nothing on the pads */
	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
	                                                        &x, &y, &touched, &clicked));
	g_assert_cmpfloat (x, ==, 0.0f);
	g_assert_cmpfloat (y, ==, 0.0f);
	g_assert_false (touched);
	g_assert_false (clicked);

	/* chunk 2: a thumb on the left pad, pressed in; the right pad touched */
	emit_abs (&tree, "event20", ABS_HAT0X, 16384);
	emit_abs (&tree, "event20", ABS_HAT0Y, -8192);
	emit_key (&tree, "event20", BTN_THUMB, 1);
	emit_abs (&tree, "event20", ABS_HAT1X, -32767);
	emit_syn (&tree, "event20");
	lrg_input_poll (LRG_INPUT (steam));

	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
	                                                        &x, &y, &touched, &clicked));
	g_assert_cmpfloat_with_epsilon (x, 16384.0f / 32767.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (y, -8192.0f / 32767.0f, 0.001f);
	g_assert_true (touched);
	g_assert_true (clicked);
	g_assert_true (lrg_input_steam_controller_is_control_pressed (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK));

	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD,
	                                                        &x, NULL, &touched, &clicked));
	g_assert_cmpfloat_with_epsilon (x, -1.0f, 0.001f);
	g_assert_true (touched);
	g_assert_false (clicked);

	/* the pads are not the sticks */
	g_assert_cmpfloat (lrg_input_get_gamepad_axis (LRG_INPUT (steam), 0, GRL_GAMEPAD_AXIS_RIGHT_X), ==, 0.0f);

	/* chunk 3: the thumb lifts: the kernel zeroes the position */
	emit_abs (&tree, "event20", ABS_HAT0X, 0);
	emit_abs (&tree, "event20", ABS_HAT0Y, 0);
	emit_key (&tree, "event20", BTN_THUMB, 0);
	emit_syn (&tree, "event20");
	lrg_input_poll (LRG_INPUT (steam));
	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
	                                                        NULL, NULL, &touched, &clicked));
	g_assert_false (touched);
	g_assert_false (clicked);
	g_assert_true (lrg_input_steam_controller_is_control_released (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK));

	/* chunk 4: something that is not a trackpad */
	g_assert_false (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_STICK,
	                                                         &x, &y, &touched, &clicked));
	g_assert_cmpfloat (x, ==, 0.0f);

	g_clear_object (&steam);
	tree_clear (&tree);
}

/* ==========================================================================
 * The 2015 pad
 * ========================================================================== */

static void
test_2015_layout (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	g_autoptr(GError) error = NULL;
	LrgInput *input;
	gfloat x = 0.0f;
	gboolean touched = FALSE;
	gboolean clicked = FALSE;

	tree_init (&tree);
	add_device (&tree, "input8", "event8", "Wireless Steam Controller", "28de", "1142", "usb-dongle/input1", FALSE, TRUE);
	add_device (&tree, "input9", "event9", "Steam Controller Motion Sensors", "28de", "1142", "usb-dongle/input1", TRUE, TRUE);
	steam = new_source (&tree);
	input = LRG_INPUT (steam);
	lrg_input_poll (input);
	g_assert_cmpint (lrg_input_steam_controller_get_family (steam, 0), ==, LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER);

	/* chunk 1: triggers run 0..255 */
	emit_abs (&tree, "event8", ABS_HAT2Y, 255);
	emit_abs (&tree, "event8", ABS_HAT2X, 32);
	emit_syn (&tree, "event8");
	lrg_input_poll (input);
	g_assert_cmpfloat_with_epsilon (lrg_input_steam_controller_get_trigger (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRIGGER),
	                                1.0f, 0.001f);
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_2));
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2));

	/* chunk 2: the right pad is on ABS_RX/RY (the right "stick"), touch on
	 * BTN_THUMB2 and its click on BTN_THUMBR */
	emit_abs (&tree, "event8", ABS_RX, 10000);
	emit_key (&tree, "event8", BTN_THUMB2, 1);
	emit_key (&tree, "event8", BTN_THUMBR, 1);
	emit_syn (&tree, "event8");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD,
	                                                        &x, NULL, &touched, &clicked));
	g_assert_cmpfloat_with_epsilon (x, 10000.0f / 32767.0f, 0.001f);
	g_assert_true (touched);
	g_assert_true (clicked);
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_THUMB));
	g_assert_true (lrg_input_steam_controller_is_control_pressed (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK));
	g_assert_cmpfloat (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_RIGHT_X), >, 0.0f);

	/* chunk 3: BTN_THUMB is a touch of the left pad, not a click */
	emit_abs (&tree, "event8", ABS_HAT0Y, 20000);
	emit_key (&tree, "event8", BTN_THUMB, 1);
	emit_syn (&tree, "event8");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
	                                                        NULL, NULL, &touched, &clicked));
	g_assert_true (touched);
	g_assert_false (clicked);
	g_assert_false (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK));

	/* the touch lifts with the position still reported: untouched wins */
	emit_key (&tree, "event8", BTN_THUMB2, 0);
	emit_syn (&tree, "event8");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_get_trackpad (steam, 0, LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD,
	                                                        &x, NULL, &touched, NULL));
	g_assert_false (touched);
	g_assert_cmpfloat (x, ==, 0.0f);

	/* chunk 4: grips are the upper back controls */
	emit_key (&tree, "event8", BTN_GRIPL, 1);
	emit_syn (&tree, "event8");
	lrg_input_poll (input);
	g_assert_true (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_BACK_LEFT_UPPER));

	/* chunk 5: no force feedback for the 2015 pad in hid-steam */
	g_assert_false (lrg_input_steam_controller_rumble (steam, 0, 0.5, 0.5, 100, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);

	g_clear_object (&steam);
	tree_clear (&tree);
}

/* ==========================================================================
 * Motion
 * ========================================================================== */

static void
test_motion_scaling (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	LrgControllerMotion motion;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	lrg_input_poll (LRG_INPUT (steam));

	/* chunk 1: gyro 16 per degree per second, accel 16384 per g */
	emit (&tree, "event21", EV_MSC, MSC_TIMESTAMP, (gint32)0xffffff00u);
	emit_abs (&tree, "event21", ABS_RX, 16 * 90);
	emit_abs (&tree, "event21", ABS_RY, -16 * 30);
	emit_abs (&tree, "event21", ABS_RZ, 8);
	emit_abs (&tree, "event21", ABS_X, 0);
	emit_abs (&tree, "event21", ABS_Y, -8192);
	emit_abs (&tree, "event21", ABS_Z, 16384);
	emit_syn (&tree, "event21");
	lrg_input_poll (LRG_INPUT (steam));

	g_assert_true (lrg_input_steam_controller_get_motion (steam, 0, &motion));
	g_assert_cmpfloat_with_epsilon (motion.gyro_x, 90.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (motion.gyro_y, -30.0f, 0.001f);
	g_assert_cmpfloat_with_epsilon (motion.gyro_z, 0.5f, 0.001f);
	g_assert_cmpfloat_with_epsilon (motion.accel_y, -0.5f, 0.001f);
	g_assert_cmpfloat_with_epsilon (motion.accel_z, 1.0f, 0.001f);
	g_assert_cmpint (motion.timestamp_us, ==, (gint64)0xffffff00u);

	/* chunk 2: the 32-bit sensor clock wraps; the time keeps going up */
	emit (&tree, "event21", EV_MSC, MSC_TIMESTAMP, 0x100);
	emit_syn (&tree, "event21");
	lrg_input_poll (LRG_INPUT (steam));
	g_assert_true (lrg_input_steam_controller_get_motion (steam, 0, &motion));
	g_assert_cmpint (motion.timestamp_us, ==, (gint64)0xffffff00u + 0x200);

	/* chunk 3: the copy helper, and the boxed type */
	{
		g_autoptr(LrgControllerMotion) copy = NULL;
		LrgControllerMotion *boxed;

		copy = lrg_controller_motion_copy (&motion);
		g_assert_cmpfloat (copy->gyro_x, ==, motion.gyro_x);
		g_assert_cmpint (copy->timestamp_us, ==, motion.timestamp_us);

		boxed = g_boxed_copy (LRG_TYPE_CONTROLLER_MOTION, &motion);
		g_assert_cmpfloat (boxed->accel_z, ==, motion.accel_z);
		lrg_controller_motion_free (boxed);
		lrg_controller_motion_free (NULL);
	}

	/* chunk 4: a pad whose sensors will not open still works, without motion */
	g_clear_object (&steam);
	remove_device (&tree, "input21", "event21");
	add_device (&tree, "input21", "event21", "Steam Controller Motion Sensors", "28de", "1302",
	            "usb-0000:00:14.0-2/input2", TRUE, FALSE);
	steam = new_source (&tree);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 1);
	g_assert_false (lrg_input_steam_controller_has_motion (steam, 0));
	motion.gyro_x = 5.0f;
	g_assert_false (lrg_input_steam_controller_get_motion (steam, 0, &motion));
	g_assert_cmpfloat (motion.gyro_x, ==, 0.0f);

	g_clear_object (&steam);
	tree_clear (&tree);
}

/* ==========================================================================
 * Dropped events and hotplug
 * ========================================================================== */

static void
test_syn_dropped (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	LrgInput *input;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	input = LRG_INPUT (steam);
	lrg_input_poll (input);

	emit_key (&tree, "event20", BTN_B, 1);
	emit_abs (&tree, "event20", ABS_X, 32767);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT));

	/*
	 * The kernel's buffer overflowed: the events up to the next report are
	 * skipped, then the state is read back from the device.  A fake node
	 * cannot answer EVIOCGKEY/EVIOCGABS, so everything is released rather
	 * than left stuck.
	 */
	emit (&tree, "event20", EV_SYN, SYN_DROPPED, 0);
	emit_key (&tree, "event20", BTN_X, 1);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT));
	g_assert_false (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_LEFT));
	g_assert_cmpfloat (lrg_input_get_gamepad_axis (input, 0, GRL_GAMEPAD_AXIS_LEFT_X), ==, 0.0f);

	/* events after the resync count again */
	emit_key (&tree, "event20", BTN_Y, 1);
	emit_syn (&tree, "event20");
	lrg_input_poll (input);
	g_assert_true (lrg_input_is_gamepad_button_down (input, 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_UP));

	g_clear_object (&steam);
	tree_clear (&tree);
}

static void
test_hotplug (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 1);

	/* chunk 1: unplugged: the slot empties */
	remove_device (&tree, "input20", "event20");
	remove_device (&tree, "input21", "event21");
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 0);
	g_assert_false (lrg_input_is_gamepad_available (LRG_INPUT (steam), 0));
	g_assert_null (lrg_input_get_gamepad_name (LRG_INPUT (steam), 0));
	g_assert_cmpint (lrg_input_steam_controller_get_family (steam, 0), ==, LRG_CONTROLLER_FAMILY_UNKNOWN);

	/* chunk 2: a node that will not open (no permission) is skipped, and
	 * not retried while it stays */
	add_device (&tree, "input20", "event20", "Steam Controller", "28de", "1302", "usb-2", FALSE, FALSE);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 0);
	write_file (tree.dev, "event20", "");
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 0);

	/* chunk 3: replugged (the device went away and came back): tried again */
	remove_device (&tree, "input20", "event20");
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 0);
	add_pad_2026 (&tree);
	g_assert_cmpint (lrg_input_steam_controller_rescan (steam), ==, 1);
	g_assert_true (lrg_input_is_gamepad_available (LRG_INPUT (steam), 0));

	/* chunk 4: the automatic rescan finds a second pad at the next poll */
	add_device (&tree, "input50", "event50", "Steam Deck", "28de", "1205", "", FALSE, TRUE);
	lrg_input_steam_controller_set_rescan_interval (steam, 0.000001);
	g_assert_cmpfloat (lrg_input_steam_controller_get_rescan_interval (steam), >, 0.0);
	g_usleep (10);
	lrg_input_poll (LRG_INPUT (steam));
	g_assert_cmpint (lrg_input_steam_controller_get_pad_count (steam), ==, 2);
	g_assert_cmpint (lrg_input_steam_controller_get_family (steam, 1), ==, LRG_CONTROLLER_FAMILY_STEAM_DECK);
	g_assert_false (lrg_input_steam_controller_has_motion (steam, 1));

	/* a negative interval is clamped to "off" */
	lrg_input_steam_controller_set_rescan_interval (steam, -3.0);
	g_assert_cmpfloat (lrg_input_steam_controller_get_rescan_interval (steam), ==, 0.0);

	g_clear_object (&steam);
	tree_clear (&tree);
}

/* ==========================================================================
 * Edges of the API
 * ========================================================================== */

static void
test_out_of_range (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	g_autoptr(GError) error = NULL;
	LrgControllerMotion motion;
	gint slots[] = { -1, 1, 4, 99 };
	guint i;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	lrg_input_poll (LRG_INPUT (steam));

	/* empty or impossible slots answer "nothing" */
	for (i = 0; i < G_N_ELEMENTS (slots); i++)
	{
		gint slot = slots[i];

		g_assert_false (lrg_input_is_gamepad_available (LRG_INPUT (steam), slot));
		g_assert_false (lrg_input_is_gamepad_button_down (LRG_INPUT (steam), slot, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
		g_assert_cmpfloat (lrg_input_get_gamepad_axis (LRG_INPUT (steam), slot, GRL_GAMEPAD_AXIS_LEFT_X), ==, 0.0f);
		g_assert_null (lrg_input_get_gamepad_name (LRG_INPUT (steam), slot));
		g_assert_false (lrg_input_get_gamepad_ids (LRG_INPUT (steam), slot, NULL, NULL));
		g_assert_null (lrg_input_steam_controller_get_event_node (steam, slot));
		g_assert_false (lrg_input_steam_controller_has_motion (steam, slot));
		g_assert_false (lrg_input_steam_controller_is_control_down (steam, slot, LRG_CONTROLLER_CONTROL_QUICK_ACCESS));
		g_assert_cmpfloat (lrg_input_steam_controller_get_trigger (steam, slot, LRG_CONTROLLER_CONTROL_LEFT_TRIGGER), ==, 0.0f);
		g_assert_false (lrg_input_steam_controller_get_trackpad (steam, slot, LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD,
		                                                         NULL, NULL, NULL, NULL));
		g_assert_false (lrg_input_steam_controller_get_motion (steam, slot, &motion));
	}

	/* controls that are not buttons, and buttons outside raylib's range */
	g_assert_false (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_GYRO));
	g_assert_false (lrg_input_steam_controller_is_control_down (steam, 0, LRG_CONTROLLER_CONTROL_LEFT_STICK));
	g_assert_false (lrg_input_steam_controller_is_control_down (steam, 0, (LrgControllerControl)999));
	g_assert_false (lrg_input_is_gamepad_button_down (LRG_INPUT (steam), 0, (GrlGamepadButton)99));
	g_assert_false (lrg_input_is_gamepad_button_down (LRG_INPUT (steam), 0, GRL_GAMEPAD_BUTTON_UNKNOWN));

	/* rumble on an empty slot */
	g_assert_false (lrg_input_steam_controller_rumble (steam, 2, 1.0, 1.0, 10, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
	g_clear_error (&error);

	/* rumble on a fake node: the node is not an evdev device with FF */
	g_assert_false (lrg_input_steam_controller_rumble (steam, 0, 1.0, 1.0, 10, &error));
	g_assert_nonnull (error);

	g_clear_object (&steam);
	tree_clear (&tree);
}

static void
test_no_sysfs (void)
{
	g_autoptr(LrgInputSteamController) steam = NULL;
	LrgInput *input;

	/* a tree with no class/input (not Linux, a container): nothing, softly */
	input = lrg_input_steam_controller_new_with_roots ("/nonexistent-lrg-sysfs", "/nonexistent-lrg-dev");
	steam = LRG_INPUT_STEAM_CONTROLLER (input);
	lrg_input_poll (input);
	g_assert_cmpint (lrg_input_steam_controller_get_pad_count (steam), ==, 0);
	g_assert_false (lrg_input_is_gamepad_available (input, 0));
	g_assert_cmpstr (lrg_input_get_name (input), ==, "Steam Controller");

	/* the default constructor reads /sys and /dev/input, but only from
	 * the first poll on: constructing it touches nothing of this machine */
	{
		g_autoptr(LrgInput) system_source = NULL;

		system_source = lrg_input_steam_controller_new ();
		g_assert_true (LRG_IS_INPUT_STEAM_CONTROLLER (system_source));
		g_assert_cmpint (lrg_input_steam_controller_get_pad_count (LRG_INPUT_STEAM_CONTROLLER (system_source)), ==, 0);
	}

	/* the defaults and properties */
	g_assert_cmpfloat_with_epsilon (lrg_input_steam_controller_get_dead_zone (steam), 0.1f, 0.0001f);
	g_assert_cmpfloat (lrg_input_steam_controller_get_rescan_interval (steam), ==, 1.0);
	g_object_set (steam, "dead-zone", 0.25f, "rescan-interval", 2.5, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_input_steam_controller_get_dead_zone (steam), 0.25f, 0.0001f);
	g_assert_cmpfloat (lrg_input_steam_controller_get_rescan_interval (steam), ==, 2.5);
	lrg_input_steam_controller_set_dead_zone (steam, 3.0f);
	g_assert_cmpfloat (lrg_input_steam_controller_get_dead_zone (steam), ==, 1.0f);
}

static void
test_merge (void)
{
	Tree tree;
	g_autoptr(LrgInputSteamController) steam = NULL;
	g_autoptr(LrgInputMock) mock = NULL;
	g_autoptr(LrgInputMerge) merge = NULL;
	guint16 vendor = 0;
	guint16 product = 0;

	tree_init (&tree);
	add_pad_2026 (&tree);
	steam = new_source (&tree);
	mock = lrg_input_mock_new ();
	merge = lrg_input_merge_new ();

	/* the Steam source first, so the slot's name and ids are the pad's */
	lrg_input_merge_add (merge, LRG_INPUT (steam));
	lrg_input_merge_add (merge, LRG_INPUT (mock));
	lrg_input_mock_set_gamepad_available (mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name (mock, 0, "Steam Virtual Gamepad");

	lrg_input_poll (LRG_INPUT (merge));
	emit_key (&tree, "event20", BTN_Y, 1);
	emit_abs (&tree, "event20", ABS_HAT2X, 32767);
	emit_syn (&tree, "event20");
	lrg_input_poll (LRG_INPUT (merge));

	g_assert_true (lrg_input_is_gamepad_available (LRG_INPUT (merge), 0));
	g_assert_true (lrg_input_is_gamepad_button_down (LRG_INPUT (merge), 0, GRL_GAMEPAD_BUTTON_RIGHT_FACE_UP));
	g_assert_cmpfloat_with_epsilon (lrg_input_get_gamepad_axis (LRG_INPUT (merge), 0, GRL_GAMEPAD_AXIS_RIGHT_TRIGGER),
	                                1.0f, 0.001f);
	g_assert_cmpstr (lrg_input_get_gamepad_name (LRG_INPUT (merge), 0), ==, "Steam Controller");
	g_assert_true (lrg_input_get_gamepad_ids (LRG_INPUT (merge), 0, &vendor, &product));
	g_assert_cmpuint (product, ==, 0x1302);

	g_clear_object (&merge);
	g_clear_object (&steam);
	tree_clear (&tree);
}

#endif /* __linux__ */

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

#ifdef __linux__
	g_test_add_func ("/input-steam-controller/discovery", test_discovery);
	g_test_add_func ("/input-steam-controller/two-pads-pairing", test_two_pads_pairing);
	g_test_add_func ("/input-steam-controller/2026/buttons-and-edges", test_2026_buttons_and_edges);
	g_test_add_func ("/input-steam-controller/2026/sticks-and-triggers", test_2026_sticks_and_triggers);
	g_test_add_func ("/input-steam-controller/2026/trackpads", test_2026_trackpads);
	g_test_add_func ("/input-steam-controller/2015/layout", test_2015_layout);
	g_test_add_func ("/input-steam-controller/motion", test_motion_scaling);
	g_test_add_func ("/input-steam-controller/syn-dropped", test_syn_dropped);
	g_test_add_func ("/input-steam-controller/hotplug", test_hotplug);
	g_test_add_func ("/input-steam-controller/out-of-range", test_out_of_range);
	g_test_add_func ("/input-steam-controller/no-sysfs", test_no_sysfs);
	g_test_add_func ("/input-steam-controller/merge", test_merge);
#endif

	return g_test_run ();
}
