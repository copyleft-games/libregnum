/* test-action-belt.c - belts and bolts that wait at the back
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

static LrgAction *
make_from (const LrgActionSpec *parts,
           LrgCartridge        *cartridge)
{
	g_autoptr(GError) error = NULL;
	LrgAction        *self = lrg_action_new (parts, cartridge, &error);

	g_assert_no_error (error);
	return self;
}

static LrgFirearm *
find_gun (void)
{
	g_autoptr(GError) error = NULL;
	LrgFirearm       *gun = lrg_firearm_find ("machine-gun-762", &error);

	g_assert_no_error (error);
	return gun;
}

static LrgAction *
make (void)
{
	g_autoptr(LrgFirearm) gun = find_gun ();
	LrgActionSpec         parts;

	lrg_firearm_get_action (gun, &parts);
	g_assert_true (parts.open_bolt && parts.belt && parts.full_auto);
	return make_from (&parts, lrg_firearm_get_cartridge (gun));
}

typedef struct
{
	guint          fired, thrown, links, clicks, jams;
	gdouble        first, last;       /* s of the first shot and the last */
	LrgActionEvent all;
} Tally;

static void
run (LrgAction *self,
     gdouble    seconds,
     Tally     *tally)
{
	const guint n = (guint) (seconds / 2.5e-4 + 0.5);
	guint       i;

	for (i = 0; i < n; i++)
	{
		const LrgActionEvent events = lrg_action_step (self, 2.5e-4);

		if (events & LRG_ACTION_EVENT_FIRED)
		{
			if (tally->fired++ == 0u)
				tally->first = 2.5e-4 * i;
			tally->last = 2.5e-4 * i;
		}
		tally->thrown += (events & LRG_ACTION_EVENT_EJECTED) != 0;
		tally->links += (events & LRG_ACTION_EVENT_LINK) != 0;
		tally->clicks += (events & LRG_ACTION_EVENT_CLICK) != 0;
		tally->jams += (events & LRG_ACTION_EVENT_JAMMED) != 0;
		tally->all |= events;
	}
}

static LrgActionReading
look (LrgAction *self)
{
	LrgActionReading now;

	lrg_action_read (self, &now);
	return now;
}

static void
use_hand (LrgAction     *self,
          LrgActionHand  what,
          Tally         *tally)
{
	g_assert_true (lrg_action_do (self, what));
	run (self, 5.5, tally);
	g_assert_cmpint (look (self).hand, ==, LRG_ACTION_HAND_NONE);
}

/* what hands do until it is ready, and how often that was something */
static guint
put_right (LrgAction *self,
           guint      most,
           Tally     *tally)
{
	guint n = 0;

	while (lrg_action_get_remedy (self) != LRG_ACTION_HAND_NONE)
	{
		g_assert_cmpuint (n++, <, most);
		use_hand (self, lrg_action_get_remedy (self), tally);
	}
	return n;
}

/* The bolt waits at the back with an empty chamber; the finger lets it go and it fires. */
static void
test_open_bolt (void)
{
	static const LrgActionEvent order[] = {
		LRG_ACTION_EVENT_FED, LRG_ACTION_EVENT_CLOSED, LRG_ACTION_EVENT_FIRED, LRG_ACTION_EVENT_UNLOCKED, LRG_ACTION_EVENT_EXTRACTED, LRG_ACTION_EVENT_EJECTED,
		LRG_ACTION_EVENT_BACK, LRG_ACTION_EVENT_HELD_OPEN
	};
	g_autoptr(LrgAction) self = make ();
	LrgActionReading     now = look (self);
	Tally                tally = { 0 };
	guint                i, t, n = 0;

	/* closed on nothing: a finger does nothing */
	g_assert_cmpfloat (now.slide, ==, 0.0);
	lrg_action_set_trigger (self, TRUE);
	run (self, 0.2, &tally);
	lrg_action_set_trigger (self, FALSE);
	run (self, 0.1, &tally);
	g_assert_cmpint (tally.all, ==, 0);
	g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_RACK);
	use_hand (self, LRG_ACTION_HAND_RACK, &tally);
	now = look (self);
	g_assert_true (now.held_open);
	g_assert_false (now.loaded);
	g_assert_cmpuint (now.left, ==, 100);
	g_assert_cmpfloat (now.slide, >, 0.1);
	g_assert_cmpfloat (now.belt, ==, 0.0);
	g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_NONE);
	/* nothing to go off by itself, however hot it is */
	lrg_action_cook_off (self);
	run (self, 0.5, &tally);
	g_assert_cmpuint (tally.fired, ==, 0);
	/* a tap: one shot, and what happens in its order */
	lrg_action_set_trigger (self, TRUE);
	for (t = 0; t < 8000u && n < G_N_ELEMENTS (order); t++)
	{
		const LrgActionEvent events = lrg_action_step (self, 5e-5);

		if (events & LRG_ACTION_EVENT_FIRED)
			lrg_action_set_trigger (self, FALSE);
		for (i = 0; i < G_N_ELEMENTS (order); i++)
			if (events & order[i])
				g_assert_cmpuint (i, ==, n++);
	}
	g_assert_cmpuint (n, ==, G_N_ELEMENTS (order));
	now = look (self);
	g_assert_true (now.held_open);
	g_assert_cmpuint (now.left, ==, 99);
	g_assert_false (now.loaded || now.spent);
	/* and it can wait there for ever */
	memset (&tally, 0, sizeof tally);
	run (self, 1.0, &tally);
	g_assert_cmpint (tally.all, ==, 0);
}

/* 200 rounds without a jam, and as fast as such guns are. */
static void
test_burst (void)
{
	g_autoptr(LrgAction) self = make ();
	Tally                tally = { 0 };
	LrgInteriorShot      shot;
	gdouble              rate;
	guint                i;

	use_hand (self, LRG_ACTION_HAND_RACK, &tally);
	for (i = 0; i < 2u; i++)
	{
		LrgActionReading now;

		memset (&tally, 0, sizeof tally);
		lrg_action_set_trigger (self, TRUE);
		run (self, 12.0, &tally);
		lrg_action_set_trigger (self, FALSE);
		run (self, 0.2, &tally);
		g_assert_cmpuint (tally.jams, ==, 0);
		g_assert_cmpuint (tally.fired, ==, 100);
		g_assert_cmpuint (tally.thrown, ==, 100);
		/* the last link lies in the tray, and the bolt has closed on nothing */
		g_assert_cmpuint (tally.links, ==, 99);
		g_assert_cmpuint (tally.clicks, ==, 1);
		now = look (self);
		g_assert_cmpuint (now.left, ==, 0);
		g_assert_true (now.link);
		g_assert_cmpfloat (now.slide, ==, 0.0);
		rate = 60.0 * (tally.fired - 1u) / (tally.last - tally.first);
		g_test_message ("%.0f rounds a minute", rate);
		/* the second belt is a little faster or slower */
		if (i == 0)
			physics_check ("firearms", "rate of a machine gun in 7.62x51", "army manuals of such guns, 650 to 950 rounds a minute", "1/min", 750.0, rate, 100.0);
		/* a new belt, and the handle back */
		g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_INSERT);
		g_assert_cmpuint (put_right (self, 2, &tally), ==, 2);
		g_assert_cmpuint (tally.links, ==, 100);
		now = look (self);
		g_assert_cmpuint (now.left, ==, 100);
		g_assert_true (now.held_open);
		g_assert_false (now.link);
	}
	g_assert_true (lrg_action_get_shot (self, &shot));
	physics_check ("firearms", "speed out of a machine gun in 7.62x51", "army manuals, ball out of 630 mm", "m/s", 840.0, shot.speed, 20.0);
}

static GBytes *
keep (LrgAction *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

/* At any moment of a burst it can be saved, and another one goes on with it to the bit. */
static void
test_save (void)
{
	g_autoptr(LrgAction) a = make ();
	g_autoptr(LrgAction) b = make ();
	g_autoptr(GBytes)    before = NULL;
	Tally                tally = { 0 };
	guint                i, k;

	use_hand (a, LRG_ACTION_HAND_RACK, &tally);
	before = keep (b);
	lrg_action_set_trigger (a, TRUE);
	for (i = 0; i < 40u; i++)
	{
		g_autoptr(GBytes)         bytes = NULL;
		g_autoptr(GBytes)         again = NULL;
		g_autoptr(LrgStateBuffer) from = NULL;
		g_autoptr(GError)         error = NULL;

		run (a, 0.0073, &tally);
		bytes = keep (a);
		from = lrg_state_buffer_new_from_bytes (bytes);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), from, &error));
		g_assert_no_error (error);
		again = keep (b);
		g_assert_true (g_bytes_equal (bytes, again));
		for (k = 0; k < 120u; k++)
			g_assert_cmpint (lrg_action_step (a, 1e-3), ==, lrg_action_step (b, 1e-3));
		{
			g_autoptr(GBytes) one = keep (a);
			g_autoptr(GBytes) other = keep (b);

			g_assert_true (g_bytes_equal (one, other));
		}
	}
	g_assert_cmpuint (tally.jams, ==, 0);
	/* what is damaged is refused and changes nothing */
	{
		g_autoptr(GBytes)         bytes = keep (a);
		g_autoptr(GBytes)         was = keep (b);
		gsize                     size;
		const guint8             *data = g_bytes_get_data (bytes, &size);
		/* after the version, 12 numbers and 19 words comes the link */
		const gsize               link = 4u + 12u * 8u + 19u * 4u;

		for (i = 0; i < size; i += 37u)
		{
			g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
			g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_bytes (part);
			g_autoptr(GError)         told = NULL;

			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), cut, &told));
			g_assert_nonnull (told);
		}
		{
			g_autofree guint8        *bad = g_memdup2 (data, size);
			g_autoptr(GBytes)         wrong = NULL;
			g_autoptr(LrgStateBuffer) from = NULL;
			g_autoptr(GError)         told = NULL;
			g_autoptr(GBytes)         now = NULL;

			memset (bad + link, 0x7f, 4);
			wrong = g_bytes_new (bad, size);
			from = lrg_state_buffer_new_from_bytes (wrong);
			g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), from, &told));
			g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
			now = keep (b);
			g_assert_true (g_bytes_equal (was, now));
		}
	}
}

/* Each jam has its cause, and hands that know it put it right. */
static void
test_jams (void)
{
	static const struct { gdouble drag; gdouble sticks; gdouble strength; LrgActionJam jam; } cases[] = {
		{ 0.0, 25.0, 0.0, LRG_ACTION_JAM_NO_FIRE }, { 0.0, 400.0, 1.0, LRG_ACTION_JAM_DOUBLE_FEED }, { 0.0, 25.0, 0.02, LRG_ACTION_JAM_SQUIB },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgAction) self = make ();
		LrgActionState       state;
		Tally                tally = { 0 };
		const gdouble        belt[6] = { 1.0, cases[i].strength, 1.0, 1.0, 1.0, 1.0 };

		lrg_action_load (self, belt, G_N_ELEMENTS (belt));
		use_hand (self, LRG_ACTION_HAND_RACK, &tally);
		lrg_action_state_init (&state);
		state.drag = cases[i].drag;
		state.sticks = cases[i].sticks;
		lrg_action_set_state (self, &state);
		lrg_action_set_trigger (self, TRUE);
		run (self, 1.0, &tally);
		lrg_action_set_trigger (self, FALSE);
		run (self, 0.2, &tally);
		g_assert_cmpuint (tally.jams, ==, 1);
		g_assert_cmpint (look (self).jam, ==, cases[i].jam);
		put_right (self, 8, &tally);
		g_assert_true (look (self).held_open);
		lrg_action_set_state (self, NULL);
		memset (&tally, 0, sizeof tally);
		lrg_action_set_trigger (self, TRUE);
		run (self, 0.5, &tally);
		g_assert_cmpuint (tally.fired, >=, 4);
		g_assert_cmpuint (tally.jams, ==, 0);
	}
	/* little gas is enough for a belt that lies in its box, and not for one that hangs far down */
	for (i = 0; i < 2u; i++)
	{
		g_autoptr(LrgFirearm) gun = find_gun ();
		g_autoptr(LrgAction)  self = NULL;
		LrgActionSpec         parts;
		Tally                 tally = { 0 };

		lrg_firearm_get_action (gun, &parts);
		parts.piston = 1.8e-4;
		if (i == 1u)
			parts.pulls = 600.0;
		self = make_from (&parts, lrg_firearm_get_cartridge (gun));
		use_hand (self, LRG_ACTION_HAND_RACK, &tally);
		memset (&tally, 0, sizeof tally);
		lrg_action_set_trigger (self, TRUE);
		run (self, 1.0, &tally);
		if (i == 0)
			g_assert_cmpuint (tally.fired, >, 8);
		else
			g_assert_cmpuint (tally.fired, ==, 1);
	}
}

/* An open bolt that is not full-auto: once for each pull.  And a box of cartridges, no belt. */
static void
test_single (void)
{
	g_autoptr(LrgFirearm) gun = find_gun ();
	g_autoptr(LrgAction)  self = NULL;
	LrgActionSpec         parts;
	Tally                 tally = { 0 };
	guint                 i;

	lrg_firearm_get_action (gun, &parts);
	parts.full_auto = parts.belt = FALSE;
	parts.capacity = 5;
	self = make_from (&parts, lrg_firearm_get_cartridge (gun));
	use_hand (self, LRG_ACTION_HAND_RACK, &tally);
	for (i = 1; i <= 5u; i++)
	{
		lrg_action_set_trigger (self, TRUE);
		run (self, 0.5, &tally);
		g_assert_cmpuint (tally.fired, ==, i);
		lrg_action_set_trigger (self, FALSE);
		run (self, 0.2, &tally);
	}
	g_assert_cmpuint (tally.links, ==, 0);
	g_assert_cmpfloat (look (self).belt, ==, 0.0);
	g_assert_cmpuint (tally.jams, ==, 0);
	/* a magazine has to come out first */
	g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_DROP);
	put_right (self, 3, &tally);
	g_assert_true (look (self).held_open);
}

static void
test_spec (void)
{
	static const LrgActionKind by_hand[] = { LRG_ACTION_KIND_BOLT, LRG_ACTION_KIND_PUMP, LRG_ACTION_KIND_REVOLVER };
	LrgActionSpec              parts;
	guint                      i;

	for (i = 0; i <= (guint) LRG_ACTION_KIND_REVOLVER; i++)
	{
		lrg_action_spec_init (&parts, (LrgActionKind) i);
		g_assert_false (parts.open_bolt || parts.belt);
		g_assert_cmpfloat (parts.pulls, ==, 0.0);
	}
	for (i = 0; i < G_N_ELEMENTS (by_hand); i++)
	{
		g_autoptr(GError) one = NULL, other = NULL;

		lrg_action_spec_init (&parts, by_hand[i]);
		parts.belt = TRUE;
		g_assert_false (lrg_action_spec_check (&parts, &one));
		g_assert_error (one, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
		parts.belt = FALSE;
		parts.open_bolt = TRUE;
		g_assert_false (lrg_action_spec_check (&parts, &other));
		g_assert_error (other, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
	}
}

/* 24 s of each older gun, with dirt, stuck cases and hands: events and states, byte by byte */
static guint64
run_old_gun (const gchar *name)
{
	g_autoptr(LrgFirearm)     gun = lrg_firearm_find (name, NULL);
	g_autoptr(LrgAction)      self = NULL;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	guint64                   hash = G_GUINT64_CONSTANT (14695981039346656037);
	LrgActionSpec             parts;
	const guint8             *data;
	gsize                     size, k;
	guint                     i;

	lrg_firearm_get_action (gun, &parts);
	self = make_from (&parts, lrg_firearm_get_cartridge (gun));
	for (i = 0; i < 24000u; i++)
	{
		LrgActionState state;
		LrgActionEvent events;

		if (i % 1200u == 0u)
		{
			lrg_action_state_init (&state);
			state.drag = 7.0 * (i / 1200u);
			state.sticks = i % 7200u == 0u ? 400.0 : 25.0;
			lrg_action_set_state (self, &state);
		}
		lrg_action_set_trigger (self, i % 300u < 90u);
		if (i % 300u == 150u && lrg_action_get_remedy (self) != LRG_ACTION_HAND_NONE)
			(void) lrg_action_do (self, lrg_action_get_remedy (self));
		events = lrg_action_step (self, 1e-3);
		hash = (hash ^ (guint64) events) * G_GUINT64_CONSTANT (1099511628211);
		if (i % 100u == 0u)
			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
	}
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_bytes_get_data (bytes, &size);
	for (k = 0; k < size; k++)
		hash = (hash ^ data[k]) * G_GUINT64_CONSTANT (1099511628211);
	return hash;
}

/* Guns without a belt do what they did before there were any: these numbers are from 0.54. */
static void
test_unchanged (void)
{
	static const struct { const gchar *name; guint64 hash; } was[] = {
		{ "pistol-1911", G_GUINT64_CONSTANT (0xb804d1e94e643a4c) }, { "pistol-9mm", G_GUINT64_CONSTANT (0x660bd18499736ae3) },
		{ "revolver-357", G_GUINT64_CONSTANT (0xbf92bdcb4af10c85) }, { "rifle-556", G_GUINT64_CONSTANT (0x05f6fe089d2afdb2) },
		{ "rifle-308", G_GUINT64_CONSTANT (0x74f2e14d9a448954) }, { "rifle-50", G_GUINT64_CONSTANT (0x2af650cc61744b6a) },
		{ "shotgun-12", G_GUINT64_CONSTANT (0xe714d5d0d8c454c3) }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (was); i++)
		g_assert_cmphex (run_old_gun (was[i].name), ==, was[i].hash);
}

/* ==========================================================================
 * In a level
 * ========================================================================== */

typedef struct
{
	LrgWorld3D          *world;
	LrgLevel            *level;
	LrgFirearmComponent *gun;
	LrgEntity3D         *entity;
	guint                fired, thrown, links, jams, tracers;
} Scene;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Scene               *scene)
{
	(void) gun;
	(void) speed;
	(void) time;
	scene->fired++;
}

static void
on_thrown (LrgFirearmComponent *gun,
           gboolean             live,
           gdouble              speed,
           Scene               *scene)
{
	(void) gun;
	(void) speed;
	g_assert_false (live);
	scene->thrown++;
}

static void
on_unlinked (LrgFirearmComponent *gun,
             Scene               *scene)
{
	(void) gun;
	scene->links++;
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           Scene               *scene)
{
	(void) gun;
	(void) jam;
	scene->jams++;
}

/* the prefab without its meshes: to make those takes a minute, and nobody looks */
static gchar *
strip_prefab (const gchar *name)
{
	g_autofree gchar  *from = g_strdup_printf ("../data/firearms/%s.rprefab", name);
	g_autofree gchar  *text = NULL;
	g_autofree gchar  *file = g_strdup_printf ("%s-%d.rprefab", name, (gint) g_random_int_range (0, G_MAXINT));
	g_autoptr(GString) bare = g_string_new (NULL);
	g_autoptr(GError)  error = NULL;
	g_auto(GStrv)      lines = NULL;
	gchar             *to = g_build_filename (g_get_tmp_dir (), file, NULL);
	guint              i;

	(void) g_file_get_contents (from, &text, NULL, &error);
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (bare, "%s\n", lines[i]);
	(void) g_file_set_contents (to, bare->str, -1, &error);
	g_assert_no_error (error);
	return to;
}

static void
open_scene (Scene       *scene,
            const gchar *prefab,
            const gchar *materials)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *full = strip_prefab (prefab);
	g_autofree gchar             *yaml = g_strdup_printf (
		"type: level\n"
		"name: belt\n"
		"materials: {%s}\n"
		"nodes:\n"
		"  - name: Floor\n"
		"    transform: {location: [0, -1, 0]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [50, 1, 50]}]}\n"
		"  - name: Gun\n"
		"    transform: {location: [0, 0.268, 0]}\n"
		"    prefab: {source: %s, storage: reference}\n", materials, full);

	memset (scene, 0, sizeof *scene);
	scene->level = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_assert_no_error (error);
	scene->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (scene->world);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (scene->level, scene->world, NULL, "../data", &error));
	g_assert_no_error (error);
	(void) g_unlink (full);
	scene->entity = lrg_world3d_find_by_name (scene->world, g_str_has_suffix (prefab, "tripod") ? "MachineGun762" : "Gun");
	g_assert_nonnull (scene->entity);
	scene->gun = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (scene->entity, LRG_TYPE_FIREARM_COMPONENT));
	g_assert_nonnull (scene->gun);
	g_signal_connect (scene->gun, "fired", G_CALLBACK (on_fired), scene);
	g_signal_connect (scene->gun, "thrown", G_CALLBACK (on_thrown), scene);
	g_signal_connect (scene->gun, "unlinked", G_CALLBACK (on_unlinked), scene);
	g_signal_connect (scene->gun, "jammed", G_CALLBACK (on_jammed), scene);
}

static void
shut_scene (Scene *scene)
{
	g_clear_object (&scene->world);
	g_clear_object (&scene->level);
}

static void
pass (Scene  *scene,
      gdouble seconds)
{
	guint i, k;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
	{
		LrgTrajectory one;

		lrg_world3d_step (scene->world, 1.0f / 60.0f);
		/* one that burns gets lighter; each is looked at once, after it was dark */
		for (k = 0; lrg_firearm_component_get_flying (scene->gun, k, &one); k++)
			if (one.time >= 0.15 && one.time < 0.15 + 1.0 / 60.0 && one.mass < 9.4999e-3)
				scene->tracers++;
	}
}

/* cartridges of the belt that are seen */
static guint
count_belt (Scene *scene)
{
	guint i, n = 0;

	for (i = 0; i < lrg_entity3d_get_n_children (scene->entity); i++)
	{
		LrgEntity3D *child = lrg_entity3d_get_child (scene->entity, i);

		if (g_strcmp0 (lrg_entity3d_get_name (child), "Belt cartridge") == 0 && lrg_entity3d_get_visible (child))
			n++;
	}
	return n;
}

static void
test_level (void)
{
	static const gchar *const prefabs[] = { "machine-gun-762", "machine-gun-762-cutaway", "machine-gun-762-tripod" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (prefabs); i++)
	{
		Scene  scene;
		guint  full, rounds, t;
		gfloat cover[4];

		open_scene (&scene, prefabs[i], "trajectory: true, barrel-heat: true, fouling: true");
		pass (&scene, 0.1);
		full = count_belt (&scene);
		g_assert_cmpuint (full, >=, 15);
		g_assert_cmpuint (full, <=, 40);
		g_object_get (scene.gun, "rounds", &rounds, NULL);
		g_assert_cmpuint (rounds, ==, 100);
		lrg_firearm_component_set_trigger (scene.gun, TRUE);
		/* until ten are left: the end of the belt has come out of the box */
		for (t = 0; t < 1200u && scene.fired < 90u; t++)
			pass (&scene, 1.0 / 60.0);
		g_assert_cmpuint (count_belt (&scene), <=, 10);
		g_assert_cmpuint (count_belt (&scene), >=, 7);
		pass (&scene, 2.0);
		g_assert_cmpuint (scene.fired, ==, 100);
		g_assert_cmpuint (scene.tracers, ==, 20);
		g_assert_cmpuint (scene.thrown, ==, 100);
		g_assert_cmpuint (scene.links, ==, 99);
		g_assert_cmpuint (scene.jams, ==, 0);
		g_assert_cmpuint (count_belt (&scene), ==, 0);
		g_assert_nonnull (lrg_world3d_find_by_name (scene.world, "Casing"));
		g_assert_nonnull (lrg_world3d_find_by_name (scene.world, "Link"));
		/* hands open the cover, lay another one in and rack it */
		lrg_firearm_component_set_trigger (scene.gun, FALSE);
		pass (&scene, 2.0);
		lrg_entity3d_get_rotation (lrg_entity3d_find_child (scene.entity, "TopCover", TRUE), cover);
		g_assert_cmpfloat (fabsf (cover[0]), >, 0.4f);
		pass (&scene, 5.0);
		lrg_entity3d_get_rotation (lrg_entity3d_find_child (scene.entity, "TopCover", TRUE), cover);
		g_assert_cmpfloat (fabsf (cover[0]), <, 1e-3f);
		g_object_get (scene.gun, "rounds", &rounds, NULL);
		g_assert_cmpuint (rounds, ==, 100);
		g_assert_cmpuint (count_belt (&scene), ==, full);
		g_assert_cmpuint (scene.links, ==, 100);
		shut_scene (&scene);
	}
}

/* Saved in the middle of a burst, another gun goes on with it. */
static void
test_level_save (void)
{
	Scene                     a, b;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) other = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GBytes)         left = NULL;
	g_autoptr(GBytes)         right = NULL;
	g_autoptr(GError)         error = NULL;

	open_scene (&a, "machine-gun-762", "trajectory: true, barrel-heat: true, fouling: true");
	open_scene (&b, "machine-gun-762", "trajectory: true, barrel-heat: true, fouling: true");
	pass (&a, 0.1);
	pass (&b, 0.1);
	lrg_firearm_component_set_trigger (a.gun, TRUE);
	pass (&a, 1.0);
	pass (&b, 1.0);
	g_assert_cmpuint (a.fired, >, 8);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.gun), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	from = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.gun), from, &error));
	g_assert_no_error (error);
	pass (&a, 1.0);
	pass (&b, 1.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.gun), one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b.gun), other);
	left = lrg_state_buffer_to_bytes (one);
	right = lrg_state_buffer_to_bytes (other);
	g_assert_true (g_bytes_equal (left, right));
	g_assert_cmpuint (count_belt (&a), ==, count_belt (&b));
	shut_scene (&a);
	shut_scene (&b);
}

static void
test_files (void)
{
	static const struct { const gchar *text; const gchar *says; } wrong[] = {
		{ "action: {kind: bolt, belt: true}\n", "/action" }, { "action: {kind: gas, belt: 3}\n", "/action/belt" }, { "action: {kind: gas, open-bolt: maybe}\n", "/action/open-bolt" },
		{ "action: {kind: gas, pulls: -1}\n", "/action/pulls" }, { "bullet: {tracer-every: 0}\n", "/bullet/tracer-every" },
	};
	g_autoptr(LrgFirearm) gun = find_gun ();
	g_autoptr(LrgFirearm) old = lrg_firearm_find ("rifle-556", NULL);
	LrgActionReading      now;
	guint                 i, n = 0;

	g_assert_cmpstr (lrg_firearm_get_sound (gun), ==, "machine-gun-762");
	{
		g_autoptr(LrgShotProfile) sound = lrg_shot_profile_new_preset ("machine-gun-762");

		g_assert_nonnull (sound);
	}
	g_assert_cmpuint (lrg_firearm_get_tracer_every (gun), ==, 5);
	g_assert_cmpuint (lrg_firearm_get_tracer_every (old), ==, 1);
	for (i = 0; i < 100u; i++)
	{
		n += lrg_firearm_is_tracer (gun, i) ? 1u : 0u;
		g_assert_false (lrg_firearm_is_tracer (old, i));
	}
	g_assert_cmpuint (n, ==, 20);
	memset (&now, 0, sizeof now);
	g_assert_cmpfloat (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_HANDLE, &now), ==, 0.0);
	now.hand = LRG_ACTION_HAND_RACK;
	now.hand_part = 0.8;
	g_assert_cmpfloat_with_epsilon (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_HANDLE, &now), 1.0, 1e-9);
	g_assert_cmpfloat (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_COVER, &now), ==, 0.0);
	now.hand = LRG_ACTION_HAND_INSERT;
	now.hand_part = 0.5;
	g_assert_cmpfloat (lrg_firearm_get_motion (gun, LRG_FIREARM_MOTION_COVER, &now), ==, 1.0);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError)     told = NULL;
		g_autoptr(LrgFirearm) made = lrg_firearm_new_from_data (wrong[i].text, -1, "x.firearm.yaml", &told);

		g_assert_null (made);
		g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		if (strstr (told->message, wrong[i].says) == NULL)
			g_error ("%s: %s", wrong[i].text, told->message);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/action-belt/open-bolt", test_open_bolt);
	g_test_add_func ("/action-belt/burst", test_burst);
	g_test_add_func ("/action-belt/save", test_save);
	g_test_add_func ("/action-belt/jams", test_jams);
	g_test_add_func ("/action-belt/single", test_single);
	g_test_add_func ("/action-belt/spec", test_spec);
	g_test_add_func ("/action-belt/unchanged", test_unchanged);
	g_test_add_func ("/action-belt/files", test_files);
	g_test_add_func ("/action-belt/level", test_level);
	g_test_add_func ("/action-belt/level-save", test_level_save);
	return g_test_run ();
}
