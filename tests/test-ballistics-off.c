/* test-ballistics-off.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * With the part "ballistics" off a shot is what it was before there was one: every
 * sound, hit, pose, scar and wound, to the last bit.  The sums were taken from the
 * library of commit 0dd0cd15, before anything of it was written; LRG_BALLISTICS_SUMS=1
 * prints them instead of holding against them.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

/* Vectors are those of the machine and what the compiler makes of them: elsewhere only
 * that the two ways to say "off" are the same is held. */
#if defined(__x86_64__) && defined(__GLIBC__) && defined(__GNUC__) && !defined(__clang__) && defined(__OPTIMIZE__) \
	&& !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#define SAME_MACHINE (1)
#else
#define SAME_MACHINE (0)
#endif

/* The last bits of sin() and log() are those of the C library, which has others for a
 * processor without FMA, and new ones now and then.  So the sums below hold only where
 * it gives what it gave when they were taken. */
static gboolean
same_library (void)
{
	static gint now = -1;

	if (now < 0)
	{
		g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
		guint                i;

		for (i = 1; i <= 2000; i++)
		{
			/* volatile: the library has to be asked, not the compiler */
			volatile gdouble x = 0.0137 * i;
			volatile gfloat  y = 0.0137f * i;
			const gdouble    d[] = {
				sin (x), cos (x), tan (x), atan (x), atan2 (x, 2.0), asin (1.0 / (1.0 + x)), acos (1.0 / (1.0 + x)), exp (-x), log (x),
				log10 (x), pow (x, 0.37), cbrt (x), tanh (x), sinh (0.1 * x), cosh (0.1 * x), hypot (x, 1.7), erf (0.2 * x), expm1 (-x), log1p (x)
			};
			const gfloat     f[] = { sinf (y), cosf (y), tanf (y), atan2f (y, 2.0f), acosf (1.0f / (1.0f + y)), expf (-y), logf (y), powf (y, 0.37f) };

			g_checksum_update (sum, (const guchar *) d, sizeof d);
			g_checksum_update (sum, (const guchar *) f, sizeof f);
		}
		if (g_getenv ("LRG_BALLISTICS_SUMS") != NULL)
			g_print ("# library %s\n", g_checksum_get_string (sum));
		now = g_str_equal (g_checksum_get_string (sum), "b63aa1b60a775f70164e5cd7bc77283ea51147d0ec789eb51c14be6bcc231d94");
	}
	return now != 0;
}

static void
hold (const gchar *what,
      GChecksum   *sum,
      const gchar *before)
{
	const gboolean same = SAME_MACHINE && same_library ();

	g_test_message ("%s: %s", what, g_checksum_get_string (sum));
	if (g_getenv ("LRG_BALLISTICS_SUMS") != NULL)
		g_print ("# %s %s\n", what, g_checksum_get_string (sum));
	else if (same)
		g_assert_cmpstr (g_checksum_get_string (sum), ==, before);
	else
		/* what else the case holds is still held */
		g_test_skip ("The sums are of another machine or C library");
}

#define ADD(sum, value) g_checksum_update (sum, (const guchar *) &(value), sizeof (value))

static void
add_mark (GChecksum            *sum,
          const LrgFailureMark *mark)
{
	const gdouble numbers[] = {
		mark->cost, mark->limit, mark->depth, mark->radius, mark->exit_radius, mark->open_radius, mark->dent_depth, mark->dent_radius,
		mark->crater_radius, mark->crater_depth, mark->scab_radius, mark->scab_depth, mark->crack_length, mark->split_length,
		mark->split_width, mark->fragment_size, mark->front_mass, mark->front_speed, mark->back_mass, mark->back_speed, mark->piece_size,
		mark->mass_out, mark->speed_out, mark->turn, mark->diameter_out, mark->length_out, mark->energy_layer, mark->energy_projectile,
		mark->energy_pieces, mark->energy_out, mark->push
	};

	g_checksum_update (sum, (const guchar *) numbers, sizeof numbers);
	ADD (sum, mark->way);
	ADD (sum, mark->through);
	ADD (sum, mark->stuck);
}

/* every kind of bullet at every angle into what a level is built of */
static void
test_panels (void)
{
	static const gchar *const made[] = { "mild-steel", "pine", "concrete", "window-glass", "cotton", "bone", "sand", "gypsum-board", "gum-rubber", "tile" };
	static const gdouble      thick[] = { 0.0008, 0.012, 0.15 };
	static const gdouble      angles[] = { 0.0, 0.6, 1.1, 1.4 };
	g_autoptr(GChecksum)      sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                     i;
	guint                     k;
	guint                     a;
	guint                     nose;

	for (i = 0; i < G_N_ELEMENTS (made); i++)
	{
		LrgSubstance *of = lrg_substance_library_get (lrg_substance_library_get_default (), made[i], NULL);

		g_assert_nonnull (of);
		for (k = 0; k < G_N_ELEMENTS (thick); k++)
			for (a = 0; a < G_N_ELEMENTS (angles); a++)
				for (nose = LRG_LOAD_NOSE_FLAT; nose <= LRG_LOAD_NOSE_POINTED; nose++)
				{
					g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (1.0, 1.0, TRUE);
					g_autoptr(GArray)          marks = NULL;
					LrgLoad                    load;
					guint                      m;

					lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, of, thick[k], 0.02);
					lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, of, thick[k], 0.0);
					lrg_load_init_projectile (&load, nose, 0.008, 0.009, 380.0, 100e6);
					if (nose == LRG_LOAD_NOSE_POINTED)
					{
						lrg_load_init_projectile (&load, nose, 0.0113, 0.0078, 800.0, 100e6);
						load.length = 0.032;
					}
					load.angle = angles[a];
					load.seed = 7;
					marks = lrg_failure_panel_strike (panel, &load);
					for (m = 0; m < marks->len; m++)
						add_mark (sum, &g_array_index (marks, LrgFailureMark, m));
				}
	}
	hold ("panels", sum, "136199b9ca32fd0426bbd2843962d9010ba80dd10cce908d9dfc8b6dd161f566");
}

static void
test_people (void)
{
	g_autoptr(GChecksum)  sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	g_autoptr(LrgOutfit)  worn = lrg_outfit_new ();
	guint                 i;

	g_assert_cmpint (lrg_outfit_add (worn, "coat", "wool 3 mm, cotton 0.3 mm", "chest belly hip shoulder* upper-arm*", NULL, NULL), ==, 0);
	for (i = 0; i < 60; i++)
	{
		const gfloat      from[3] = { 2.0f, 0.2f + 0.025f * (gfloat) i, -0.12f + 0.004f * (gfloat) i };
		const gfloat      way[3] = { -1.0f, 0.02f, 0.05f };
		g_autoptr(GArray) tracks = NULL;
		LrgLoad           load;
		guint             t;

		lrg_load_init_projectile (&load, i % 2 ? LRG_LOAD_NOSE_POINTED : LRG_LOAD_NOSE_ROUND, i % 2 ? 0.0079 : 0.008, i % 2 ? 0.0079 : 0.009, i % 2 ? 715.0 : 360.0, 100e6);
		load.length = i % 2 ? 0.0266 : 0.0155;
		tracks = lrg_anatomy_shoot (body, worn, NULL, NULL, 0, from, way, &load);
		for (t = 0; t < tracks->len; t++)
		{
			const LrgWoundTrack *track = &g_array_index (tracks, LrgWoundTrack, t);
			const gdouble        numbers[] = { track->speed_in, track->speed_skin, track->speed_out, track->depth, track->energy_worn, track->energy_body,
			                                   track->energy_out, track->hole_in, track->hole_out, track->yaw_out, track->mass_out, track->torn };

			g_checksum_update (sum, (const guchar *) numbers, sizeof numbers);
			ADD (sum, track->exit);
			ADD (sum, track->entry);
		}
	}
	hold ("people", sum, "6f22d1ab70a03c17cc21f76b372aede1544f3474514e6ea7d4e7e49aeec5ef86");
}

/* ---- a gun in a level ---- */

static void
sum_sound (LrgAirSoundBus *bus,
           LrgAirPulse    *sound,
           GChecksum      *sum)
{
	guint         n;
	const gfloat *samples = lrg_air_pulse_get_samples (sound, &n);
	const gdouble time = lrg_air_pulse_get_time (sound);
	const guint   kind = lrg_air_pulse_get_kind (sound);

	g_checksum_update (sum, (const guchar *) samples, (gssize) (n * sizeof (gfloat)));
	ADD (sum, time);
	ADD (sum, kind);
}

static void
sum_hit (LrgAirGunComponent *gun,
         LrgImpact          *blow,
         gfloat             *point,
         gfloat             *normal,
         guint               body,
         gdouble             time,
         GChecksum          *sum)
{
	ADD (sum, blow->speed);
	ADD (sum, blow->mass);
	ADD (sum, blow->surface);
	ADD (sum, blow->seed);
	g_checksum_update (sum, (const guchar *) point, 3 * sizeof (gfloat));
	g_checksum_update (sum, (const guchar *) normal, 3 * sizeof (gfloat));
	ADD (sum, time);
	g_object_set_data (G_OBJECT (gun), "hits", GUINT_TO_POINTER (GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (gun), "hits")) + 1u));
}

/* A yard with a floor, walls, things and a pane, shot at from flat to steep. */
static gchar *
shoot_about (const gchar *switches,
             const gchar *profile,
             gboolean     penetrates)
{
	static const gchar *const surfaces[] = { "tile", "concrete", "metal", "soil", "wood", "glass" };
	g_autoptr(GString)        text = g_string_new ("type: level\nname: yard\ndefault_view: 3d\n");
	g_autoptr(GChecksum)      sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_autofree gchar         *dir = g_dir_make_tmp ("ballistics-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "yard.rlevel", NULL);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgLevel)       level = NULL;
	const gfloat              ear[3] = { 3.0f, 1.6f, -3.0f };
	LrgEntity3D              *entity;
	LrgAirGunComponent       *gun;
	guint                     i;
	guint                     s;

	if (switches != NULL)
		g_string_append_printf (text, "materials: {%s}\n", switches);
	g_string_append (text, "nodes:\n");
	for (i = 0; i < G_N_ELEMENTS (surfaces); i++)
		g_string_append_printf (text,
			"  - name: Floor%u\n"
			"    transform: {location: [%d, -0.1, -10]}\n"
			"    physics: {body: static, shapes: [{kind: box, half_extents: [1, 0.1, 12]}]}\n"
			"    components: [{type: air-surface3d, props: {material: %s}}]\n", i, 2 * (gint) i, surfaces[i]);
	g_string_append (text,
		"  - name: Wall\n"
		"    transform: {location: [5, 1.5, -22]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [8, 1.5, 0.1]}]}\n"
		"    components: [{type: air-surface3d, props: {material: brick}}]\n");
	for (i = 0; i < 6; i++)
		g_string_append_printf (text,
			"  - name: Panel%u\n"
			"    transform: {location: [%d, 1.6, -12]}\n"
			"    visual: {kind: primitive, primitive: cube, params: {size_x: 1.2, size_y: 0.8, size_z: %s}}\n"
			"    physics: {body: %s, shapes: [{kind: box, half_extents: [0.6, 0.4, 0.01]}]}\n"
			"    components: [{type: failure-panel3d, props: {made-of: %s}}]\n", i, 2 * (gint) i,
			i % 2 ? "0.02" : "0.002", i % 3 ? "static" : "dynamic", i % 2 ? "pine" : "mild-steel");
	g_string_append_printf (text,
		"  - name: Gun\n"
		"    transform: {location: [0, 1.0, 0]}\n"
		"    components: [{type: air-gun3d, props: {profile: %s, max-casings: 8, penetrates: %s}}]\n", profile, penetrates ? "true" : "false");
	g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	entity = lrg_world3d_find_by_name (world, "Gun");
	gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT));
	g_signal_connect (gun, "hit", G_CALLBACK (sum_hit), sum);
	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (sum_sound), sum);
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (world), ear);
	for (s = 0; s < 6; s++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	for (i = 0; i < 18; i++)
	{
		const gfloat at[3] = { 2.0f * (gfloat) (i % 6u), 1.0f, 0.0f };
		const gfloat turn[3] = { i < 6 ? -0.06f : i < 12 ? -0.25f : 0.05f, 0.01f, 0.0f };

		lrg_entity3d_set_position (entity, at);
		lrg_entity3d_set_rotation_euler (entity, turn);
		lrg_air_gun_component_reload (gun);
		g_assert_true (lrg_air_gun_component_fire (gun, 1, 0.0));
		for (s = 0; s < 5; s++)
			lrg_world3d_step (world, 1.0f / 60.0f);
		lrg_air_gun_component_release (gun);
	}
	g_assert_cmpuint (GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (gun), "hits")), >=, 18);
	{
		g_autoptr(GPtrArray) panels = lrg_world3d_find_with_component (world, LRG_TYPE_RIGID_BODY_COMPONENT);

		for (i = 0; i < panels->len; i++)
		{
			LrgEntity3D  *thing = g_ptr_array_index (panels, i);
			LrgComponent *panel = lrg_entity3d_get_component (thing, LRG_TYPE_FAILURE_COMPONENT);
			gfloat        at[3];

			lrg_entity3d_get_world_position (thing, at);
			ADD (sum, at);
			if (panel != NULL && lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)) != NULL)
			{
				LrgFailureSheet          *sheet = lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel));
				g_autoptr(LrgStateBuffer) state = lrg_state_buffer_new ();
				g_autoptr(GBytes)         bytes = NULL;
				gsize                     size = 0;
				gconstpointer             data;

				lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (sheet), state);
				bytes = lrg_state_buffer_to_bytes (state);
				data = g_bytes_get_data (bytes, &size);
				g_checksum_update (sum, data, (gssize) size);
			}
		}
	}
	return g_strdup (g_checksum_get_string (sum));
}

static void
test_shots (gconstpointer data)
{
	static const struct
	{
		const gchar *name;
		const gchar *switches;
		const gchar *profile;
		gboolean     penetrates;
		const gchar *before;
	} ways[] = {
		{ "plain", NULL, "rifle-556", FALSE, "665c0e1bb44f7184f75cff41f7fc7483697d858b790c91213d102b452fdaf567" },
		{ "through", NULL, "pistol-9mm", TRUE, "c42ac150eeb4c87d808a50d79242693ba0b06c88617b0c868af180c444fa828d" },
		{ "breaking", "breaking: on, wounds: on", "rifle-308", FALSE, "d54449f03792bc2d245ac4dfbe4116f0c617f8bc0cedd6027268fe55a3f7743a" },
		{ "shot", "breaking: on", "shotgun-12", TRUE, "f999a3a8d44aabcfa3718593dbfb76fe285785ab16faad0096d6f30af5baf65c" }
	};
	const guint       i = GPOINTER_TO_UINT (data);
	g_autofree gchar *sum = shoot_about (ways[i].switches, ways[i].profile, ways[i].penetrates);

	g_test_message ("%s: %s", ways[i].name, sum);
	if (g_getenv ("LRG_BALLISTICS_SUMS") != NULL)
		g_print ("# %s %s\n", ways[i].name, sum);
	else if (SAME_MACHINE)
		g_assert_cmpstr (sum, ==, ways[i].before);
	{
		/* said to be off, whatever its settings */
		g_autofree gchar *said = g_strdup_printf ("%s%sballistics: {on: off, factor: 3}", ways[i].switches != NULL ? ways[i].switches : "",
		                                          ways[i].switches != NULL ? ", " : "");
		g_autofree gchar *off = shoot_about (said, ways[i].profile, ways[i].penetrates);

		g_assert_cmpstr (off, ==, sum);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ballistics-off/panels", test_panels);
	g_test_add_func ("/ballistics-off/people", test_people);
	g_test_add_data_func ("/ballistics-off/plain", GUINT_TO_POINTER (0), test_shots);
	g_test_add_data_func ("/ballistics-off/through", GUINT_TO_POINTER (1), test_shots);
	g_test_add_data_func ("/ballistics-off/breaking", GUINT_TO_POINTER (2), test_shots);
	g_test_add_data_func ("/ballistics-off/shot", GUINT_TO_POINTER (3), test_shots);
	return g_test_run ();
}
