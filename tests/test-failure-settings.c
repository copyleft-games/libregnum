/* test-failure-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What happens under a load is off until switched on: by the thing, its level or its
 * project; each part works without the others; what is off changes nothing.
 */

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include <libregnum.h>
#include "failure-fixture.h"

static void
test_cascade (void)
{
	g_autoptr(LrgFailureSettings) thing = lrg_failure_settings_new ();
	g_autoptr(LrgFailureSettings) level = lrg_failure_settings_new ();
	g_autoptr(LrgFailureSettings) project = lrg_failure_settings_new ();
	g_autoptr(LrgFailureSettings) nobody = lrg_failure_settings_new_resolved (NULL, NULL, NULL);
	guint                         i;

	/* nobody says anything: all off, the real numbers */
	for (i = 0; i <= LRG_FAILURE_PART_DUST; i++)
	{
		g_assert_false (lrg_failure_settings_is_on (nobody, i));
		g_assert_false (lrg_failure_settings_is_on (thing, i));
		g_assert_cmpint (lrg_failure_settings_get_switch (nobody, i), ==, LRG_FAILURE_SWITCH_OFF);
	}
	g_assert_false (lrg_failure_settings_is_on (NULL, LRG_FAILURE_PART_SCARS));
	/* the nearest word counts */
	lrg_failure_settings_set_all (project, LRG_FAILURE_SWITCH_ON);
	lrg_failure_settings_set_switch (level, LRG_FAILURE_PART_DUST, LRG_FAILURE_SWITCH_OFF);
	lrg_failure_settings_set_switch (thing, LRG_FAILURE_PART_THROUGH, LRG_FAILURE_SWITCH_OFF);
	g_object_set (project, "strength", 2.0, "dust-amount", 3.0, "constants", "wood-blow 5, crack-most 10", NULL);
	g_object_set (level, "strength", 0.5, "constants", "crack-most 12", NULL);
	{
		g_autoptr(LrgFailureSettings) all = lrg_failure_settings_new_resolved (thing, level, project);
		gdouble                       strength;
		gdouble                       dust;

		g_assert_true (lrg_failure_settings_is_on (all, LRG_FAILURE_PART_OUTCOMES));
		g_assert_true (lrg_failure_settings_is_on (all, LRG_FAILURE_PART_SCARS));
		g_assert_false (lrg_failure_settings_is_on (all, LRG_FAILURE_PART_THROUGH));
		g_assert_false (lrg_failure_settings_is_on (all, LRG_FAILURE_PART_DUST));
		g_object_get (all, "strength", &strength, "dust-amount", &dust, NULL);
		g_assert_cmpfloat (strength, ==, 0.5);
		g_assert_cmpfloat (dust, ==, 3.0);
		g_assert_cmpfloat (lrg_failure_settings_get_constant (all, "wood-blow"), ==, 5.0);
		g_assert_cmpfloat (lrg_failure_settings_get_constant (all, "crack-most"), ==, 12.0);
		g_assert_cmpfloat (lrg_failure_settings_get_constant (all, "glass-hole"), ==, 2.4);
	}
}

static void
test_files (void)
{
	static const gchar *const wrong[] = {
		"failure: {outcomes: perhaps}", "failure: {scar: on}", "failure: {strength: -1}", "failure: {strength: nan}", "failure: [on]",
		"failure: {constants: {wood-glow: 2}}", "failure: {constants: {crack-most: 1e9}}", "failure: {constants: 3}"
	};
	g_autoptr(LrgFailureSettings) a = lrg_failure_settings_new ();
	g_autoptr(LrgFailureSettings) b = lrg_failure_settings_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *again = NULL;
	g_auto(GStrv)                 names = lrg_failure_settings_list_constants ();
	guint                         i;

	g_assert_true (lrg_failure_settings_load_from_data (a, "name: game\nproject:\n  failure:\n    outcomes: on\n    dust: off\n    strength: 1.5\n"
	                                                       "    constants: {wood-blow: 4.5}\n", -1, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_failure_settings_is_on (a, LRG_FAILURE_PART_OUTCOMES));
	g_assert_cmpint (lrg_failure_settings_get_switch (a, LRG_FAILURE_PART_DUST), ==, LRG_FAILURE_SWITCH_OFF);
	g_assert_cmpint (lrg_failure_settings_get_switch (a, LRG_FAILURE_PART_SCARS), ==, LRG_FAILURE_SWITCH_AS_ABOVE);
	text = lrg_failure_settings_to_data (a);
	g_assert_true (lrg_failure_settings_load_from_data (b, text, -1, &error));
	g_assert_no_error (error);
	again = lrg_failure_settings_to_data (b);
	g_assert_cmpstr (text, ==, again);
	/* a project that says nothing of it */
	g_assert_true (lrg_failure_settings_load_from_data (b, "name: game\nphysics: {gravity: [0, -9.81, 0]}\n", -1, &error));
	/* what makes no sense is told and changes nothing */
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) told = NULL;
		g_autofree gchar *now = NULL;

		g_assert_false (lrg_failure_settings_load_from_data (b, wrong[i], -1, &told));
		g_assert_nonnull (told);
		now = lrg_failure_settings_to_data (b);
		g_assert_cmpstr (now, ==, text);
	}
	/* each constant has a real value and says where it is from */
	for (i = 0; names[i] != NULL; i++)
	{
		gdouble value;

		g_assert_nonnull (lrg_failure_settings_describe_constant (names[i], &value));
		g_assert_cmpfloat (lrg_failure_settings_get_constant (NULL, names[i]), ==, value);
		g_assert_true (lrg_failure_settings_set_constant (b, names[i], value));
	}
	g_assert_cmpuint (i, >, 30);
	g_assert_false (lrg_failure_settings_set_constant (b, "none", 1.0));
	g_assert_false (lrg_failure_settings_set_constant (b, "crack-most", INFINITY));
	/* the same from a file; one that is not there or makes no sense changes nothing */
	{
		g_autoptr(LrgFailureSettings) c = lrg_failure_settings_new ();
		g_autofree gchar             *folder = g_dir_make_tmp ("lrg-failure-XXXXXX", &error);
		g_autofree gchar             *path = NULL;
		g_autofree gchar             *read = NULL;
		g_autofree gchar             *kept = NULL;

		g_assert_no_error (error);
		path = g_build_filename (folder, "failure.yaml", NULL);
		g_assert_false (lrg_failure_settings_load_from_file (c, path, &error));
		g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
		g_clear_error (&error);
		g_assert_true (g_file_set_contents (path, text, -1, NULL));
		g_assert_true (lrg_failure_settings_load_from_file (c, path, &error));
		g_assert_no_error (error);
		read = lrg_failure_settings_to_data (c);
		g_assert_cmpstr (read, ==, text);
		g_assert_true (g_file_set_contents (path, wrong[0], -1, NULL));
		g_assert_false (lrg_failure_settings_load_from_file (c, path, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		kept = lrg_failure_settings_to_data (c);
		g_assert_cmpstr (kept, ==, text);
		g_assert_cmpint (g_unlink (path), ==, 0);
		g_assert_cmpint (g_rmdir (folder), ==, 0);
	}
}

/* A panel twice as strong takes more, one with other constants breaks otherwise; the
 * real ones written down are the same as none. */
static void
test_numbers (void)
{
	const Stuff *const            stuffs[] = { &stuff_mild_steel, &stuff_pine, &stuff_concrete, &stuff_glass, &stuff_aramid };
	g_autoptr(LrgFailureSettings) strong = lrg_failure_settings_new ();
	g_autoptr(LrgFailureSettings) real = lrg_failure_settings_new ();
	g_auto(GStrv)                 names = lrg_failure_settings_list_constants ();
	guint                         i;
	guint                         k;

	g_object_set (strong, "strength", 2.0, NULL);
	for (i = 0; names[i] != NULL; i++)
		(void) lrg_failure_settings_set_constant (real, names[i], lrg_failure_settings_get_constant (NULL, names[i]));
	for (i = 0; i < G_N_ELEMENTS (stuffs); i++)
	{
		LrgFailureMark marks[3];
		LrgLoad        load;

		load_9mm (&load, 370.0);
		for (k = 0; k < 3; k++)
		{
			g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
			g_autoptr(GArray)          out = NULL;

			(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) stuffs[i], i == 0 ? 0.002 : 0.02, 0.0);
			lrg_failure_panel_set_settings (panel, k == 1 ? strong : k == 2 ? real : NULL);
			out = lrg_failure_panel_strike (panel, &load);
			marks[k] = g_array_index (out, LrgFailureMark, 0);
		}
		g_test_message ("%s: limit %.0f m/s, twice as strong %.0f", stuffs[i]->name, marks[0].limit, marks[1].limit);
		g_assert_cmpfloat (marks[1].limit, >, 1.1 * marks[0].limit);
		g_assert_cmpmem (&marks[0], sizeof marks[0], &marks[2], sizeof marks[2]);
	}
	{
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
		g_autoptr(GArray)          out = NULL;
		LrgLoad                    load;

		g_assert_true (lrg_failure_settings_set_constant (real, "crack-most", 7.0));
		load_9mm (&load, 370.0);
		(void) lrg_failure_panel_add_layer (panel, ask_stuff, (gpointer) &stuff_glass, 0.006, 0.0);
		lrg_failure_panel_set_settings (panel, real);
		out = lrg_failure_panel_strike (panel, &load);
		g_assert_cmpuint (g_array_index (out, LrgFailureMark, 0).cracks, ==, 7);
	}
}

/* ------------------------------------------------------------------ */

static const gchar range_text[] =
	"type: level\nname: range\ndefault_view: 3d\nnodes:\n"
	"  - {name: Floor, guid: a1000000-0000-4000-8000-000000000001, transform: {location: [0, -0.1, -4]},"
	" physics: {body: static, shapes: [{kind: box, half_extents: [6, 0.1, 8]}]}}\n"
	"  - {name: Front, guid: a1000000-0000-4000-8000-000000000002, transform: {location: [0, 1.5, -4]},"
	" visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.02}},"
	" physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.01]}]}%s}\n"
	"  - {name: Back, guid: a1000000-0000-4000-8000-000000000003, transform: {location: [0, 1.5, -5]},"
	" visual: {kind: primitive, primitive: cube, params: {size_x: 1, size_y: 1, size_z: 0.1}},"
	" physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 0.5, 0.05]}]}%s}\n"
	"  - {name: Gun, guid: a1000000-0000-4000-8000-000000000007, transform: {location: [0, 1.5, 0]},"
	" components: [{type: air-gun3d, props: {profile: pistol-9mm, spread: 0, max-casings: 4}}]}\n%s";

typedef struct
{
	LrgWorld3D *world;
	LrgLevel   *level;
	guint64     digest;
	guint       hits;
	gchar      *folder;
} Range;

static void
eat (Range         *range,
     gconstpointer  data,
     gsize          size)
{
	const guchar *p = data;

	while (size-- > 0)
		range->digest = (range->digest ^ *p++) * G_GUINT64_CONSTANT (1099511628211);
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Range          *range)
{
	const gdouble time = lrg_air_pulse_get_time (sound);
	guint         n;
	const gfloat *p = lrg_air_pulse_get_samples (sound, &n);

	eat (range, &time, sizeof time);
	eat (range, p, n * sizeof *p);
}

static void
on_hit (LrgAirGunComponent *gun,
        LrgImpact          *blow,
        gfloat             *point,
        gfloat             *normal,
        guint               body,
        gdouble             time,
        Range              *range)
{
	eat (range, &blow->speed, sizeof blow->speed);
	eat (range, point, 3 * sizeof *point);
	range->hits++;
}

/* @front, @back: more of the two walls; @more: nodes; @project: a project file */
static void
range_begin (Range       *range,
             const gchar *front,
             const gchar *back,
             const gchar *more,
             const gchar *project)
{
	g_autofree gchar *text = g_strdup_printf (range_text, front, back, more);
	g_autofree gchar *path = NULL;
	g_autofree gchar *manifest = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat      ear[3] = { 0.4f, 1.6f, -1.0f };
	LrgEntity3D      *gun;

	memset (range, 0, sizeof *range);
	range->digest = G_GUINT64_CONSTANT (14695981039346656037);
	range->folder = g_dir_make_tmp ("failure-XXXXXX", NULL);
	path = g_build_filename (range->folder, "range.rlevel", NULL);
	manifest = g_build_filename (range->folder, "project.ryaml", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	if (project != NULL)
		g_assert_true (g_file_set_contents (manifest, project, -1, NULL));
	range->world = lrg_world3d_new ();
	range->level = lrg_level_load_world3d (path, range->world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_remove (manifest);
	(void) g_rmdir (range->folder);
	gun = lrg_world3d_find_by_name (range->world, "Gun");
	g_signal_connect (lrg_entity3d_get_component (gun, LRG_TYPE_AIR_GUN_COMPONENT), "hit", G_CALLBACK (on_hit), range);
	g_signal_connect (lrg_air_sound_bus_get (range->world), "sound", G_CALLBACK (on_sound), range);
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (range->world), ear);
}

static void
range_shoot (Range *range,
             guint  shots)
{
	LrgEntity3D *gun = lrg_world3d_find_by_name (range->world, "Gun");
	const guint  begin = lrg_world3d_get_entity_count (range->world);
	guint        i;

	lrg_world3d_step (range->world, 1.0f / 60.0f);
	g_assert_true (lrg_air_gun_component_fire (LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (gun, LRG_TYPE_AIR_GUN_COMPONENT)), shots, 0.1));
	for (i = 0; i < 40; i++)
	{
		lrg_world3d_step (range->world, 1.0f / 60.0f);
		{
			/* the node of failure3d is one more all the time */
			const guint n = lrg_world3d_get_entity_count (range->world) - begin;

			eat (range, &n, sizeof n);
		}
	}
}

static void
range_end (Range *range)
{
	g_object_unref (range->level);
	g_object_unref (range->world);
	g_free (range->folder);
}

static LrgFailureComponent *
panel_of (Range       *range,
          const gchar *name)
{
	return LRG_FAILURE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (range->world, name), LRG_TYPE_FAILURE_COMPONENT));
}

static guint
scars_on (Range       *range,
          const gchar *name)
{
	LrgFailureSheet *sheet = lrg_failure_component_get_sheet (panel_of (range, name));

	return sheet != NULL ? lrg_failure_sheet_get_n_scars (sheet) : 0u;
}

#define PINE  ", components: [{type: failure-panel3d, props: {made-of: pine, waits: true}}]"
#define STONE ", components: [{type: failure-panel3d, props: {made-of: concrete, waits: true}}]"
/* finer choices alone, and with the one switch on */
#define CHOICES(props) "  - {name: What happens, guid: a1000000-0000-4000-8000-000000000008, components: [{type: failure3d, props: {" props "}}]}\n"
#define LEVEL(props) CHOICES (props) "materials: {breaking: on}\n"

/* Panels that are there and off are as if they were not: every sample, every hit,
 * every entity. */
static void
test_off (void)
{
	static const struct { const gchar *front; const gchar *back; const gchar *more; } ways[] = {
		/* twice nothing: it goes the same way each time */
		{ "", "", "" }, { "", "", "" }, { PINE, STONE, "" }, { PINE, STONE, LEVEL ("outcomes: off, scars: off, through: off, splinters: off, dust: off") },
		{ PINE, STONE, CHOICES ("strength: 3") },
		/* nothing is on beneath a switch that is off */
		{ PINE, STONE, CHOICES ("outcomes: on, scars: on, through: on, splinters: on, dust: on, everything: on") }
	};
	guint64 first = 0;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (ways); i++)
	{
		Range range;

		range_begin (&range, ways[i].front, ways[i].back, ways[i].more, NULL);
		range_shoot (&range, 4);
		g_assert_cmpuint (range.hits, >=, 4);
		if (i == 0)
			first = range.digest;
		else
		{
			g_test_message ("%u: %" G_GINT64_MODIFIER "x, without %" G_GINT64_MODIFIER "x", i, range.digest, first);
			g_assert_cmpuint (range.digest, ==, first);
		}
		if (i > 1)
		{
			g_assert_null (lrg_failure_component_get_sheet (panel_of (&range, "Front")));
			g_assert_false (lrg_world3d_has_destruction (range.world) && lrg_destruction_world_get_count (lrg_world3d_get_destruction (range.world)) > 0);
		}
		range_end (&range);
	}
}

/* One switch at a time. */
static void
test_each (void)
{
	static const gchar *const alone[] = {
		LEVEL ("scars: off, through: off, splinters: off, dust: off"), LEVEL ("outcomes: off, through: off, splinters: off, dust: off"),
		LEVEL ("outcomes: off, scars: off, splinters: off, dust: off"), LEVEL ("outcomes: off, scars: off, through: off, dust: off"),
		LEVEL ("outcomes: off, scars: off, through: off, splinters: off"),
		LEVEL ("outcomes: on, scars: on, through: on, splinters: on, dust: on")
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (alone); i++)
	{
		const gboolean all = i == 5;
		Range          range;
		guint          pieces;
		guint          dust;

		range_begin (&range, PINE, STONE, alone[i], NULL);
		range_shoot (&range, 1);
		pieces = lrg_failure_component_get_n_pieces (panel_of (&range, "Front")) + lrg_failure_component_get_n_pieces (panel_of (&range, "Back"));
		dust = 0;
		{
			g_autoptr(GPtrArray) clouds = lrg_world3d_find_with_component (range.world, LRG_TYPE_PARTICLE_COMPONENT);

			dust = clouds->len;
		}
		g_test_message ("%u: %u hits, %u and %u scars, %u pieces, %u clouds", i, range.hits, scars_on (&range, "Front"), scars_on (&range, "Back"), pieces, dust);
		/* the second wall is hit when a bullet goes on through the first */
		g_assert_cmpuint (range.hits >= 2, ==, all || i == LRG_FAILURE_PART_THROUGH);
		g_assert_cmpuint (scars_on (&range, "Front"), ==, all || i == LRG_FAILURE_PART_SCARS ? 1u : 0u);
		g_assert_cmpuint (scars_on (&range, "Back"), ==, all ? 1u : 0u);
		g_assert_cmpuint (pieces > 0, ==, all || i == LRG_FAILURE_PART_SPLINTERS);
		g_assert_cmpuint (dust > 0, ==, all || i == LRG_FAILURE_PART_DUST);
		range_end (&range);
	}
}

/* By the project; one thing says no, one gun does as ever. */
static void
test_project (void)
{
	Range range;

	range_begin (&range, PINE, ", components: [{type: failure-panel3d, props: {made-of: concrete, scars: off}}]", "",
	             "name: game\nmaterials: {breaking: on}\nfailure:\n  splinters: off\n  dust: off\n");
	g_assert_nonnull (lrg_failure_settings_get_project (range.world));
	range_shoot (&range, 1);
	g_assert_cmpuint (scars_on (&range, "Front"), ==, 1);
	g_assert_cmpuint (scars_on (&range, "Back"), ==, 0);
	g_assert_cmpuint (range.hits, >=, 2);
	/* switched off while the game runs: what is there stays, nothing is added */
	g_object_set (panel_of (&range, "Front"), "outcomes", LRG_FAILURE_SWITCH_OFF, "scars", LRG_FAILURE_SWITCH_OFF, "through", LRG_FAILURE_SWITCH_OFF, NULL);
	range_shoot (&range, 1);
	g_assert_cmpuint (scars_on (&range, "Front"), ==, 1);
	range_end (&range);

	range_begin (&range, PINE, STONE, LEVEL ("scars: on"), NULL);
	g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (range.world, "Gun"), LRG_TYPE_AIR_GUN_COMPONENT), "materials", FALSE, "damage", 0.0, NULL);
	range_shoot (&range, 1);
	g_assert_cmpuint (scars_on (&range, "Front"), ==, 0);
	range_end (&range);
}

/* The switch all parts of materials share says it too, on every step. */
static void
test_parts (void)
{
	Range range;

	/* the project: everything breaks, at half its strength, but nothing makes dust */
	range_begin (&range, PINE, STONE, "", "name: game\nmaterials:\n  breaking: {factor: 0.5, dust: 0, crack-most: 12}\n");
	range_shoot (&range, 1);
	g_assert_cmpuint (scars_on (&range, "Front"), ==, 1);
	g_assert_cmpuint (scars_on (&range, "Back"), ==, 1);
	{
		LrgFailureSettings *rules = lrg_failure_component_get_settings (panel_of (&range, "Front"));

		g_assert_true (lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_SPLINTERS));
		g_assert_false (lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_DUST));
		g_assert_cmpfloat (lrg_failure_settings_get_constant (rules, "crack-most"), ==, 12.0);
	}
	range_end (&range);
	/* the level says no, one thing says yes; what the level chose finer counts for it */
	range_begin (&range, PINE, ", components: [{type: failure-panel3d, props: {made-of: concrete}}, {type: material-parts3d, props: {parts: breaking}}]",
	             CHOICES ("dust: off") "materials: {breaking: off}\n", "name: game\nmaterials: {breaking: on}\n");
	range_shoot (&range, 1);
	g_assert_null (lrg_failure_component_get_sheet (panel_of (&range, "Front")));
	{
		LrgFailureSettings       *rules = lrg_failure_component_get_settings (panel_of (&range, "Back"));
		LrgFailureLevelComponent *node = LRG_FAILURE_LEVEL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (range.world, "What happens"), LRG_TYPE_FAILURE_LEVEL_COMPONENT));

		g_assert_true (lrg_failure_level_component_get_settings (node) == lrg_failure_settings_get_level (range.world));
		g_assert_cmpint (lrg_failure_settings_get_switch (lrg_failure_level_component_get_settings (node), LRG_FAILURE_PART_DUST), ==, LRG_FAILURE_SWITCH_OFF);
		g_assert_true (lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_SCARS));
		g_assert_false (lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_DUST));
	}
	range_end (&range);
	/* a level in its own file, as the panel Materials of the editor writes it */
	range_begin (&range, PINE, STONE, "materials: {breaking: {splinters: 0}}\n", NULL);
	range_shoot (&range, 1);
	g_assert_cmpuint (scars_on (&range, "Front"), ==, 1);
	g_assert_cmpuint (lrg_failure_component_get_n_pieces (panel_of (&range, "Front")), ==, 0);
	range_end (&range);
	/* and nobody: as before */
	range_begin (&range, PINE, STONE, "", "name: game\n");
	range_shoot (&range, 1);
	g_assert_null (lrg_failure_component_get_sheet (panel_of (&range, "Front")));
	range_end (&range);
}

/* Things that only say what they weigh take part when everything does. */
static void
test_everything (void)
{
	Range range;
	guint i;

	for (i = 0; i < 3; i++)
	{
		LrgEntity3D *front;

		range_begin (&range, ", components: [{type: weight3d, props: {made-of: pine}}]", ", components: [{type: weight3d, props: {made-of: concrete}}]",
		             i == 0 ? "" : i == 1 ? LEVEL ("everything: off") : "materials: {breaking: on}\n", NULL);
		range_shoot (&range, 1);
		front = lrg_world3d_find_by_name (range.world, "Front");
		if (i < 2)
			g_assert_null (lrg_entity3d_get_component (front, LRG_TYPE_FAILURE_COMPONENT));
		else
		{
			g_assert_cmpuint (scars_on (&range, "Front"), ==, 1);
			g_assert_cmpuint (scars_on (&range, "Back"), ==, 1);
		}
		range_end (&range);
	}
}

/* A game that is saved after some shots and loaded into the level as it was at first. */
static void
test_saved (void)
{
	g_autoptr(GBytes) bytes = NULL;
	Range             range;

	range_begin (&range, PINE, STONE, LEVEL ("outcomes: on, scars: on, through: on"), NULL);
	range_shoot (&range, 3);
	g_assert_cmpuint (scars_on (&range, "Front"), >=, 1);
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_world3d_get_destruction (range.world)), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	{
		const guint front = scars_on (&range, "Front");
		const guint back = scars_on (&range, "Back");

		range_end (&range);
		range_begin (&range, PINE, STONE, LEVEL ("outcomes: on, scars: on, through: on"), NULL);
		lrg_world3d_step (range.world, 1.0f / 60.0f);
		g_assert_cmpuint (scars_on (&range, "Front"), ==, 0);
		{
			g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (bytes);
			g_autoptr(GError)         error = NULL;

			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_world3d_get_destruction (range.world)), in, &error));
			g_assert_no_error (error);
		}
		g_assert_cmpuint (scars_on (&range, "Front"), ==, front);
		g_assert_cmpuint (scars_on (&range, "Back"), ==, back);
		/* and it is seen */
		lrg_world3d_step (range.world, 1.0f / 60.0f);
		g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (
			lrg_entity3d_get_component (lrg_world3d_find_by_name (range.world, "Front"), LRG_TYPE_MESH_RENDERER_COMPONENT))));
	}
	range_end (&range);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/failure-settings/cascade", test_cascade);
	g_test_add_func ("/failure-settings/files", test_files);
	g_test_add_func ("/failure-settings/numbers", test_numbers);
	g_test_add_func ("/failure-settings/off", test_off);
	g_test_add_func ("/failure-settings/each", test_each);
	g_test_add_func ("/failure-settings/project", test_project);
	g_test_add_func ("/failure-settings/parts", test_parts);
	g_test_add_func ("/failure-settings/everything", test_everything);
	g_test_add_func ("/failure-settings/saved", test_saved);
	return g_test_run ();
}
