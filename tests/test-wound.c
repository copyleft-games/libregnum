/* test-wound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bullets through somebody, and what bleeds, without a level.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

#include "lrg-physics-check.h"

/* ==========================================================================
 * The law of soft tissue
 * ========================================================================== */

static gdouble
ball_depth (gdouble diameter,
            gdouble speed)
{
	LrgLoad ball;
	gdouble yaw = 0.02;

	lrg_load_init_projectile (&ball, LRG_LOAD_NOSE_ROUND, 7850.0 * G_PI / 6.0 * diameter * diameter * diameter, diameter, speed, 0.0);
	ball.length = diameter;
	return lrg_load_go_through_tissue (&ball, NULL, LRG_TISSUE_MUSCLE, 10.0, &yaw);
}

/* A ball of lead, by its size in inches and its speed in feet per second. */
static gdouble
buckshot (gdouble inches,
          gdouble feet)
{
	const gdouble d = 0.0254 * inches;
	LrgLoad       ball;
	gdouble       yaw = 0.02;

	lrg_load_init_projectile (&ball, LRG_LOAD_NOSE_ROUND, 11000.0 * G_PI / 6.0 * d * d * d, d, 0.3048 * feet, 0.0);
	ball.length = d;
	return lrg_load_go_through_tissue (&ball, NULL, LRG_TISSUE_MUSCLE, 10.0, &yaw) / 0.0254;
}

/* Sends @bullet into gelatine: how deep it lies at 45 and at 90 degrees, what 30 cm take,
 * how deep it gets. */
static void
send (LrgLoad *bullet,
      gdouble *turned,
      gdouble *across,
      gdouble *given,
      gdouble *deep)
{
	const gdouble came = lrg_load_get_energy (bullet);
	gdouble       yaw = 0.02;

	*turned = *across = *given = *deep = 0.0;
	while (bullet->speed > 0.0 && *deep < 3.0)
	{
		*deep += lrg_load_go_through_tissue (bullet, NULL, LRG_TISSUE_MUSCLE, 0.001, &yaw);
		if (*turned == 0.0 && yaw > G_PI_4)
			*turned = *deep;
		if (*across == 0.0 && yaw >= G_PI_2)
			*across = *deep;
		if (*deep < 0.3005)
			*given = came - lrg_load_get_energy (bullet);
	}
}

static LrgLoad
rifle (gdouble mass,
       gdouble diameter,
       gdouble length,
       gdouble speed)
{
	LrgLoad bullet;

	lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_POINTED, mass, diameter, speed, 100e6);
	bullet.length = length;
	return bullet;
}

static void
test_gelatine (void)
{
	LrgLoad bullet;
	gdouble yaw = 0.02;
	gdouble before;
	gdouble turned;
	gdouble across;
	gdouble given;
	gdouble deep;
	guint   i;
	/* Brass Fetcher, Maximum Effective Range of Buckshot, table 4: shells at 25 yards, and
	 * two of single balls off its figure 10 */
	static const struct { const gchar *name; gdouble inches, feet, deep; } shots[] = {
		{ "#4", 0.24, 1022.0, 9.8 }, { "#1", 0.30, 902.0, 13.7 }, { "00", 0.33, 1085.0, 15.8 }, { "00", 0.33, 1125.0, 16.3 },
		{ "00", 0.33, 540.0, 8.75 }, { "#1", 0.30, 640.0, 9.75 }
	};

	/* what the constants were fitted to is held here, and is no proof of anything */
	g_assert_cmpfloat (fabs (1e3 * ball_depth (0.0045, 180.0) - 85.0), <, 5.0);
	bullet = rifle (0.0079, 0.0079, 0.0268, 704.0);
	send (&bullet, &turned, &across, &given, &deep);
	g_test_message ("M43: 45 degrees after %.0f mm, across after %.0f, %.0f J given to 30 cm, %.0f mm deep", 1e3 * turned, 1e3 * across, given, 1e3 * deep);
	g_assert_cmpfloat (fabs (1e3 * across - 192.0), <, 10.0);
	/* it does not break up, as those do not */
	g_assert_cmpfloat (fabs (bullet.mass - 0.0079), <, 1e-9);
	/* allowed is twice the standard deviation of the three shots, 1440, 1470 and 1360 J */
	physics_off ("wounds", "energy a bullet of 7.62x39 mm with a steel core gives to 30 cm of gelatine", "Kerkhoff et al. 2025, M43-PS: 1360 to 1470 J", "J", 1423.3, given, 113.7, 200.0);

	bullet = rifle (0.0080, 0.0079, 0.0235, 694.0);
	send (&bullet, &turned, &across, &given, &deep);
	g_test_message ("M67: across after %.0f mm, %.0f J given to 30 cm (measured: 1120 to 1290)", 1e3 * across, given);
	/* the same of 1120, 1290 and 1170 J */
	physics_off ("wounds", "energy one with a lead core gives to them", "Kerkhoff et al. 2025, M67: 1120 to 1290 J", "J", 1193.3, given, 174.7, 340.0);
	physics_check ("wounds", "one with a lead core lies across after", "Kerkhoff et al. 2025, M67: 175, 225 and 250 mm", "mm", 217.0, 1e3 * across, 42.0);

	physics_check ("wounds", "4.5 mm steel ball at 100 m/s in 10 % gelatine", "regression DoP = 0.584 v - 20.12 (BMJ Military Health 168, 124)", "mm",
	               38.3, 1e3 * ball_depth (0.0045, 100.0), 4.0);
	physics_check ("wounds", "4.8 mm steel ball at 728 m/s, which just stops in a block of 330 mm", "Wen et al. 2013, table 1", "mm",
	               330.0, 1e3 * ball_depth (0.0048, 728.0), 60.0);
	for (i = 0; i < G_N_ELEMENTS (shots); i++)
		physics_check ("wounds", physics_words ("%s buckshot at %.0f m/s in 10 %% gelatine", shots[i].name, 0.3048 * shots[i].feet),
		               "Brass Fetcher, buckshot, table 4 and figure 10", "mm", 25.4 * shots[i].deep, 25.4 * buckshot (shots[i].inches, shots[i].feet),
		               0.15 * 25.4 * shots[i].deep);

	/* 9 mm NATO, full metal jacket: 124 grains, 1156 feet per second */
	lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_ROUND, 0.00804, 0.00901, 352.3, 100e6);
	bullet.length = 0.0155;
	before = lrg_load_get_energy (&bullet);
	lrg_load_go_through_tissue (&bullet, NULL, LRG_TISSUE_MUSCLE, 0.15, &yaw);
	physics_check ("wounds", "energy 9 mm NATO leaves in the first 15 cm of gelatine", "Gaylord et al. 2013: 172 foot pounds", "J",
	               233.2, before - lrg_load_get_energy (&bullet), 47.0);

	/* .45 full metal jacket, 230 grains at 839 feet per second: it went through 31 inches of
	 * 10 % gelatine and on into a vest, so that is the least.  Ours turns over after 15 cm
	 * (neck-round, a guess), and one that never does would come 760 mm deep; but then 9 mm
	 * NATO would leave too little in the first 15 cm.  One of both laws is too simple. */
	lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_ROUND, 0.0149, 0.01143, 255.7, 100e6);
	bullet.length = 0.0168;
	send (&bullet, &turned, &across, &given, &deep);
	physics_off ("wounds", ".45 full metal jacket at 256 m/s in 10 % gelatine, at least", "Shooting Illustrated 2011: more than 31 inches", "mm", 787.0, 1e3 * deep, 118.0, 320.0);

	/* 5.56 mm M855, 62 grains, 2850 feet per second: two profiles in Roberts 2008 (NDIA),
	 * read off his picture: necks of 8 and 18.5 cm, 30 and 40 cm deep in all */
	bullet = rifle (0.00402, 0.0057, 0.0232, 868.7);
	send (&bullet, &turned, &across, &given, &deep);
	physics_check ("wounds", "5.56 mm M855 at 869 m/s in gelatine turns after", "Roberts 2008 (NDIA): 80 and 185 mm", "mm", 132.0, 1e3 * turned, 53.0);
	physics_check ("wounds", "breaks up, and is stopped after", "Roberts 2008 (NDIA): 300 and 400 mm", "mm", 350.0, 1e3 * deep, 50.0);
	g_assert_cmpfloat (bullet.mass, <, 0.004);
	/* slower, from far away, it stays whole */
	bullet = rifle (0.00402, 0.0057, 0.0232, 700.0);
	send (&bullet, &turned, &across, &given, &deep);
	g_assert_cmpfloat (fabs (bullet.mass - 0.00402), <, 1e-9);
}

/* ==========================================================================
 * Ways through somebody
 * ========================================================================== */

static LrgLoad
nine (void)
{
	LrgLoad bullet;

	lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, 360.0, 100e6);
	bullet.length = 0.0155;
	return bullet;
}

static void
check_energy (const LrgWoundTrack *track,
              gdouble              came)
{
	g_assert_cmpfloat (fabs (track->energy_worn + track->energy_body + track->energy_out - came), <, 1e-6 * came + 1e-9);
	g_assert_cmpfloat (track->energy_worn, >=, 0.0);
	g_assert_cmpfloat (track->energy_body, >=, -1e-9);
}

static GArray *
shoot (LrgOutfit     *outfit,
       const LrgLoad *load,
       gfloat         x,
       gfloat         y,
       gfloat         z,
       gfloat         dx,
       gfloat         dy,
       gfloat         dz)
{
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	const gfloat          from[3] = { x, y, z };
	const gfloat          way[3] = { dx, dy, dz };
	GArray               *tracks = lrg_anatomy_shoot (body, outfit, NULL, NULL, 0, from, way, load);
	gdouble               came = lrg_load_get_energy (load);
	guint                 i;

	for (i = 0; i < tracks->len; i++)
	{
		const LrgWoundTrack *track = &g_array_index (tracks, LrgWoundTrack, i);
		g_autofree gchar    *text = lrg_wound_track_describe (track);

		g_test_message ("%s", text);
		check_energy (track, came);
		came = track->energy_out;
	}
	return tracks;
}

static LrgOutfit *
worn (const gchar *name,
      const gchar *layers,
      const gchar *covers)
{
	LrgOutfit        *outfit = lrg_outfit_new ();
	g_autoptr(GError) error = NULL;

	lrg_outfit_add (outfit, name, layers, covers, NULL, &error);
	g_assert_no_error (error);
	return outfit;
}

/* A fragment, clothes in front of somebody, and bone in the way. */
static void
test_before (void)
{
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	const gfloat          chest[3] = { 3.0f, 1.28f, 0.05f };
	const gfloat          thigh[3] = { 3.0f, 0.70f, -0.10f };
	const gfloat          beside[3] = { 3.0f, 0.70f, -0.135f };
	const gfloat          way[3] = { -1.0f, 0.0f, 0.0f };
	static const gchar *const worn[] = { NULL, "cotton 0.3 mm", "cotton 0.3 mm, denim 1 mm, wool 3 mm", "aramid-cloth 9 mm" };
	gdouble               low = 5.0;
	gdouble               high = 400.0;
	gdouble               was = G_MAXDOUBLE;
	guint                 i;

	/* the speed from which on a fragment of 1.10 g, 5.4 mm across, goes through skin.  This
	 * is known of the goat's, from what is told of that paper and not from itself */
	for (i = 0; i < 30; i++)
	{
		const gdouble     v = 0.5 * (low + high);
		g_autoptr(GArray) tracks = NULL;
		LrgLoad           piece;

		lrg_load_init_projectile (&piece, LRG_LOAD_NOSE_FLAT, 0.0011, 0.00538, v, 1e9);
		piece.length = 0.00635;
		tracks = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, chest, way, &piece);
		g_assert_cmpuint (tracks->len, >, 0);
		if (g_array_index (tracks, LrgWoundTrack, 0).depth > 0.004)
			high = v;
		else
			low = v;
	}
	physics_off ("wounds", "a fragment of 1.10 g goes through skin from", "Breeze et al., V50 of goats' skin (abstract)", "m/s", 97.8, high, 20.0, 60.0);

	/* the more there is in front, the slower it comes to the skin; thin cloth does hardly
	 * anything (told by the review PMC6208714), a vest holds */
	for (i = 0; i < G_N_ELEMENTS (worn); i++)
	{
		g_autoptr(LrgOutfit)  outfit = lrg_outfit_new ();
		g_autoptr(GArray)     tracks = NULL;
		const LrgWoundTrack  *track;
		LrgLoad               bullet;

		if (worn[i] != NULL)
			g_assert_cmpint (lrg_outfit_add (outfit, "worn", worn[i], "chest", NULL, NULL), ==, 0);
		lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_ROUND, 0.00804, 0.00901, 352.3, 100e6);
		bullet.length = 0.0155;
		tracks = lrg_anatomy_shoot (body, outfit, NULL, NULL, 0, chest, way, &bullet);
		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_test_message ("%s: %.1f m/s at the skin, %.1f behind", worn[i] != NULL ? worn[i] : "nothing", track->speed_skin, track->speed_out);
		g_assert_cmpfloat (track->speed_skin, <, was);
		if (i == 1)
			g_assert_cmpfloat (track->speed_skin, >, 0.98 * 352.3);
		g_assert_cmpint (track->outcome == LRG_WOUND_OUTCOME_STOPPED, ==, i == 3);
		was = track->speed_skin;
	}

	/* the same thigh with the bone in the way and beside it */
	{
		g_autoptr(GArray)    through = NULL;
		g_autoptr(GArray)    past = NULL;
		const LrgWoundTrack *a;
		const LrgWoundTrack *b;
		LrgLoad              bullet;

		lrg_load_init_projectile (&bullet, LRG_LOAD_NOSE_ROUND, 0.00804, 0.00901, 352.3, 100e6);
		bullet.length = 0.0155;
		through = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, thigh, way, &bullet);
		past = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, beside, way, &bullet);
		a = &g_array_index (through, LrgWoundTrack, 0);
		b = &g_array_index (past, LrgWoundTrack, 0);
		g_test_message ("thigh: %.0f m/s behind bone after %.0f mm, %.0f beside it after %.0f mm", a->speed_out, 1e3 * a->depth, b->speed_out, 1e3 * b->depth);
		g_assert_cmpfloat (a->speed_out, <, 0.9 * b->speed_out);
	}
}

static void
test_ways (void)
{
	const LrgLoad        bullet = nine ();
	LrgLoad              small = bullet;
	const LrgWoundTrack *track;

	{
		/* the outside of the upper arm, from the front: muscle only */
		g_autoptr(LrgOutfit) shirt = worn ("shirt", "cotton 0.25 mm", "chest belly shoulder* upper-arm*");
		g_autoptr(GArray)    tracks = shoot (shirt, &bullet, 3.0f, 1.300f, -0.282f, -1.0f, 0.0f, 0.0f);

		g_assert_cmpuint (tracks->len, ==, 1);
		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_THROUGH);
		g_assert_cmpstr (track->region, ==, "upper-arm.L");
		g_assert_false (track->bone_hit);
		g_assert_cmpstr (track->artery, ==, "");
		g_assert_cmpuint (track->garments_in, ==, 1);
		g_assert_cmpuint (track->garments_out, ==, 1);
		g_assert_cmpfloat (track->through[LRG_TISSUE_SKIN], >, 0.002);
		g_assert_cmpfloat (track->through[LRG_TISSUE_MUSCLE], >, 0.03);
		g_assert_cmpfloat (track->energy_worn, <, 0.05 * lrg_load_get_energy (&bullet));
	}
	{
		/* through the bone of it */
		g_autoptr(GArray) tracks = shoot (NULL, &bullet, 3.0f, 1.2885f, -0.2615f, -1.0f, 0.0f, 0.0f);

		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_true (track->bone_hit);
		g_assert_cmpfloat (track->hole_out, >, 1.3 * track->hole_in);
	}
	{
		/* the thigh, where the large artery is */
		g_autoptr(GArray) tracks = shoot (NULL, &bullet, 3.0f, 0.740f, -0.0800f, -1.0f, 0.0f, 0.0f);

		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpstr (track->artery, ==, "femoral artery.L");
		g_assert_cmpfloat (track->artery_opening, >, 1e-5);
	}
	{
		g_autoptr(LrgOutfit) vest = worn ("vest", "aramid-cloth 9 mm", "chest belly");
		g_autoptr(GArray)    tracks = shoot (vest, &bullet, 3.0f, 1.280f, 0.05f, -1.0f, 0.0f, 0.0f);

		g_assert_cmpuint (tracks->len, ==, 1);
		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_STOPPED);
		g_assert_cmpint (track->stopped_by, ==, 0);
		g_assert_cmpfloat (track->energy_body, ==, 0.0);
	}
	{
		/* along the forearm */
		g_autoptr(GArray) tracks = shoot (NULL, &bullet, 3.0f, 1.1085f, -0.4269f, -1.0f, 0.0f, 0.0f);

		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_GRAZE);
	}
	{
		g_autoptr(GArray) tracks = shoot (NULL, &bullet, 3.0f, 1.9f, 0.0f, -1.0f, 0.0f, 0.0f);

		g_assert_cmpuint (tracks->len, ==, 0);
	}
	{
		/* 25 m/s are a bruise: skin holds up to some 29 */
		g_autoptr(GArray) tracks = NULL;

		small.speed = 25.0;
		tracks = shoot (NULL, &small, 3.0f, 0.70f, 0.1f, -1.0f, 0.0f, 0.0f);
		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_BRUISE);
	}
	{
		/* 90 m/s stay in there */
		g_autoptr(GArray) tracks = NULL;

		small.speed = 90.0;
		tracks = shoot (NULL, &small, 3.0f, 0.70f, 0.1f, -1.0f, 0.0f, 0.0f);
		track = &g_array_index (tracks, LrgWoundTrack, 0);
		g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_LODGED);
		g_assert_cmpfloat (track->speed_out, ==, 0.0);
	}
	{
		/* from the side: an arm, and then the chest */
		g_autoptr(GArray) tracks = shoot (NULL, &bullet, -0.02f, 1.30f, -3.0f, 0.0f, 0.0f, 1.0f);

		g_assert_cmpuint (tracks->len, >=, 2);
		g_assert_cmpstr (g_array_index (tracks, LrgWoundTrack, 0).region, ==, "upper-arm.L");
		g_assert_cmpstr (g_array_index (tracks, LrgWoundTrack, 1).region, ==, "chest");
		g_assert_cmpfloat (g_array_index (tracks, LrgWoundTrack, 1).through[LRG_TISSUE_LUNG], >, 0.02);
		g_assert_true (g_array_index (tracks, LrgWoundTrack, 1).trunk);
	}
}

/* Where somebody stands makes no difference, nor how they are turned. */
static void
test_pose (void)
{
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	g_autoptr(LrgRig)     rig = lrg_rig_new_from_file ("../examples/data/photoreal-game/people/person.rig.yaml", NULL);
	g_autoptr(GArray)     here = NULL;
	g_autoptr(GArray)     there = NULL;
	g_autofree gfloat    *palette = NULL;
	const LrgLoad         bullet = nine ();
	const gfloat          from[3] = { 3.0f, 1.30f, -0.282f };
	const gfloat          way[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat          from2[3] = { 10.0f - 0.282f, 1.30f, -3.0f + 2.0f };
	const gfloat          way2[3] = { 0.0f, 0.0f, 1.0f };
	guint                 n;
	guint                 i;

	g_assert_nonnull (rig);
	n = lrg_rig_get_n_bones (rig);
	g_assert_cmpuint (lrg_anatomy_fit (body, rig), >, 50);
	palette = g_new0 (gfloat, 16 * n);
	for (i = 0; i < n; i++)
	{
		gfloat *m = palette + 16 * i;

		/* x to -z, z to x; and 10 m along x, 2 along z */
		m[2] = -1.0f;
		m[5] = 1.0f;
		m[8] = 1.0f;
		m[12] = 10.0f;
		m[14] = 2.0f;
		m[15] = 1.0f;
	}
	here = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, from, way, &bullet);
	there = lrg_anatomy_shoot (body, NULL, NULL, palette, n, from2, way2, &bullet);
	g_assert_cmpuint (here->len, ==, 1);
	g_assert_cmpuint (there->len, ==, 1);
	{
		const LrgWoundTrack *a = &g_array_index (here, LrgWoundTrack, 0);
		const LrgWoundTrack *b = &g_array_index (there, LrgWoundTrack, 0);

		g_assert_cmpstr (a->region, ==, b->region);
		g_assert_cmpfloat (fabs (a->depth - b->depth), <, 2e-3);
		g_assert_cmpfloat (fabs (a->speed_out - b->speed_out), <, 3.0);
		for (i = 0; i < 3; i++)
			g_assert_cmpfloat (fabsf (a->entry_rest[i] - b->entry_rest[i]), <, 2e-3f);
	}
}

static void
test_odd (void)
{
	static const gdouble odd[] = { 0.0, -1.0, 1e-30, 1e30, NAN, INFINITY };
	LrgLoad              bullet = nine ();
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	const gfloat         from[3] = { 3.0f, 1.3f, 0.0f };
	const gfloat         way[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat         nowhere[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat         nan3[3] = { NAN, 0.0f, 0.0f };
	guint                i;
	guint                k;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
		for (k = 0; k < 4; k++)
		{
			LrgLoad           other = bullet;
			g_autoptr(GArray) tracks = NULL;
			gdouble           yaw = odd[i];

			if (k == 0)
				other.speed = odd[i];
			else if (k == 1)
				other.mass = odd[i];
			else if (k == 2)
				other.diameter = odd[i];
			else
				other.length = odd[i];
			tracks = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, from, way, &other);
			lrg_load_go_through_tissue (&other, NULL, LRG_TISSUE_MUSCLE, odd[i], &yaw);
			if (tracks->len > 0)
				g_assert_true (isfinite (g_array_index (tracks, LrgWoundTrack, 0).energy_body));
		}
	{
		g_autoptr(GArray) a = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, from, nowhere, &bullet);
		g_autoptr(GArray) b = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, nan3, way, &bullet);
		g_autoptr(GArray) c = NULL;
		const gfloat      inside[3] = { 0.0f, 1.3f, 0.0f };

		g_assert_cmpuint (a->len, ==, 0);
		g_assert_cmpuint (b->len, ==, 0);
		/* a muzzle that is in somebody */
		c = lrg_anatomy_shoot (body, NULL, NULL, NULL, 0, inside, way, &bullet);
		g_assert_cmpuint (c->len, ==, 1);
	}
}

static void
test_files (void)
{
	static const gchar *const broken[] = {
		"", "[]", "regions: 3", "regions: []", "regions:\n  - {name: a}", "regions:\n  - {name: a, bone: b, from: [0, 0, 0], to: [0, 1, 0], radii: [0, 0]}",
		"regions:\n  - {name: a, bone: b, from: [0, 0, 0], to: [0, 1, 0], radii: [1, 1], what: 2}", "organs:\n  - {name: a, bone: b, kind: artery}"
	};
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgAnatomy) one = lrg_anatomy_new_from_data ("regions:\n  - {name: block, bone: hips, from: [0, 0, 0], to: [0, 1, 0], radii: [0.1, 0.1]}\n", -1, &error);
	const gfloat          middle[3] = { 0.0f, 0.5f, 0.0f };
	const gchar          *region = NULL;
	guint                 i;

	g_assert_no_error (error);
	g_assert_cmpint (lrg_anatomy_get_tissue_at (one, middle, &region), ==, LRG_TISSUE_MUSCLE);
	g_assert_cmpstr (region, ==, "block");
	for (i = 0; i < G_N_ELEMENTS (broken); i++)
	{
		g_assert_null (lrg_anatomy_new_from_data (broken[i], -1, &error));
		g_assert_error (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE);
		g_clear_error (&error);
	}
	{
		g_autoptr(LrgOutfit) outfit = lrg_outfit_new_from_data ("worn:\n"
		                                                        "  - {name: jumper, layers: wool 3 mm, covers: chest shoulder*}\n"
		                                                        "  - {name: jacket, layers: 'waxed-cotton 0.5 mm, cotton 0.2 mm', covers: '*', part: coat}\n", -1, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_outfit_get_n (outfit), ==, 2);
		g_assert_true (lrg_outfit_covers (outfit, 0, "shoulder.R"));
		g_assert_false (lrg_outfit_covers (outfit, 0, "forearm.R"));
		g_assert_true (lrg_outfit_covers (outfit, 1, "forearm.R"));
		g_assert_cmpstr (lrg_outfit_get_part (outfit, 1), ==, "coat");
	}
	g_assert_null (lrg_outfit_new_from_data ("worn:\n  - {name: a}", -1, &error));
	g_assert_nonnull (error);
}

/* ==========================================================================
 * Bleeding
 * ========================================================================== */

static void
test_pigs (void)
{
	/* 37 kg, 6 mm wide opening in the femoral artery, 45 s */
	g_autoptr(LrgBleeding) pig = lrg_bleeding_new (37.0);
	LrgWoundTrack          track;
	guint                  i;

	memset (&track, 0, sizeof track);
	track.outcome = LRG_WOUND_OUTCOME_THROUGH;
	track.artery_radius = 0.00275;
	track.artery_opening = G_PI * 0.003 * 0.003;
	track.hole_in = 0.02;
	lrg_bleeding_add_wound (pig, &track);
	for (i = 0; i < 45 * 60; i++)
		lrg_bleeding_advance (pig, 1.0 / 60.0);
	/* 18.8 +- 5.2 % (PubMed 19741385); the opening is fitted to it: no proof */
	g_test_message ("%.1f %% of the blood is gone", 100.0 * lrg_bleeding_get_loss (pig));
	g_assert_cmpfloat (fabs (100.0 * lrg_bleeding_get_loss (pig) - 18.8), <, 2.0);
}

/* A track of an arm, muscle only. */
static LrgWoundTrack
arm_track (void)
{
	const LrgLoad     bullet = nine ();
	g_autoptr(GArray) tracks = shoot (NULL, &bullet, 3.0f, 1.300f, -0.282f, -1.0f, 0.0f, 0.0f);

	return g_array_index (tracks, LrgWoundTrack, 0);
}

static void
test_clotting (void)
{
	g_autoptr(LrgBleeding) person = lrg_bleeding_new (75.0);
	const LrgWoundTrack    track = arm_track ();
	LrgBleedingFlow        flow;
	gdouble                first;
	gdouble                sum = 0.0;
	gdouble                over = 0.0;
	guint                  i;

	g_assert_cmpint (lrg_bleeding_add_wound (person, &track), ==, 0);
	lrg_bleeding_advance (person, 0.1);
	lrg_bleeding_get_flow (person, 0, &flow);
	first = flow.rate;
	g_test_message ("an arm bleeds %.1f ml a minute at first", first * 6e7);
	for (i = 0; i < 3600; i++)
	{
		lrg_bleeding_advance (person, 1.0);
		lrg_bleeding_get_flow (person, 0, &flow);
		sum += flow.inside + flow.front + flow.back;
		if (over == 0.0 && flow.rate < 0.05 * first)
			over = i / 60.0;
	}
	g_test_message ("in all %.0f ml, over after %.1f minutes", sum * 1e6, over);
	/* bleeding time after Ivy, 2 to 9 minutes; clot-time is chosen by it: no proof */
	g_assert_cmpfloat (over, >, 2.0);
	g_assert_cmpfloat (over, <, 9.0);
	/* the amount is kept */
	g_assert_cmpfloat (fabs (5.25e-3 - lrg_bleeding_get_volume (person) - flow.lost), <, 1e-12);
	g_assert_cmpfloat (fabs (sum - flow.lost), <, 1e-6);
	g_assert_cmpfloat (flow.lost, >, 1e-5);
	g_assert_cmpfloat (flow.lost, <, 1.5e-4);
}

/* Blows: what each region gets, and how much it bleeds and where to. */
static void
test_blows (void)
{
	static const struct { const gchar *region; LrgWoundOutcome outcome; gboolean bone; gdouble low, high; } cases[] = {
		{ "head", LRG_WOUND_OUTCOME_GRAZE, FALSE, 60e-6, 120e-6 },
		{ "chest", LRG_WOUND_OUTCOME_CLOSED, TRUE, 450e-6, 700e-6 },
		{ "thigh.L", LRG_WOUND_OUTCOME_CLOSED, TRUE, 900e-6, 1500e-6 },
		{ "upper-arm.R", LRG_WOUND_OUTCOME_CLOSED, TRUE, 100e-6, 750e-6 }
	};
	g_autoptr(LrgAnatomy) body = lrg_anatomy_new ();
	LrgWoundTrack         track;
	guint                 i, k;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgBleeding) person = lrg_bleeding_new (75.0), again = lrg_bleeding_new (75.0);
		g_autoptr(GBytes)      saved = NULL;
		g_autoptr(GError)      error = NULL;
		g_autofree gchar      *says = NULL;
		LrgBleedingFlow        flow;
		LrgWoundTrack          half;
		gdouble                front = 0.0;

		g_assert_true (lrg_anatomy_injure (body, cases[i].region, 1.0, &track));
		g_assert_cmpint (track.outcome, ==, cases[i].outcome);
		g_assert_cmpstr (track.region, ==, cases[i].region);
		g_assert_cmpint (track.bone_hit, ==, cases[i].bone);
		/* on the skin in front, looking forward */
		g_assert_cmpfloat (track.entry_normal[0], >, 0.8f);
		says = lrg_wound_track_describe (&track);
		g_assert_nonnull (strstr (says, "skin"));
		g_assert_cmpint (lrg_bleeding_add_wound (person, &track), ==, 0);
		for (k = 0; k < 3600; k++)
		{
			lrg_bleeding_advance (person, 1.0);
			lrg_bleeding_get_flow (person, 0, &flow);
			front += flow.front + flow.back;
		}
		g_test_message ("%s: %.0f ml in an hour, %.0f outside", says, 1e6 * flow.lost, 1e6 * front);
		g_assert_cmpfloat (flow.lost, >, cases[i].low);
		g_assert_cmpfloat (flow.lost, <, cases[i].high);
		if (cases[i].outcome == LRG_WOUND_OUTCOME_CLOSED)
			g_assert_cmpfloat (front, ==, 0.0);
		else
			g_assert_cmpfloat (front, >, 0.0);
		/* a save keeps what it is */
		saved = lrg_bleeding_save (person);
		g_assert_true (lrg_bleeding_load (again, saved, &error));
		g_assert_no_error (error);
		g_assert_cmpint (lrg_bleeding_get_track (again, 0)->outcome, ==, cases[i].outcome);
		/* half as bad, half as much; more than all is all */
		g_assert_true (lrg_anatomy_injure (body, cases[i].region, 0.5, &half));
		g_assert_cmpfloat_with_epsilon (half.torn, 0.5 * track.torn, 1e-9);
		g_assert_true (lrg_anatomy_injure (body, cases[i].region, 7.0, &half));
		g_assert_cmpfloat (half.torn, ==, track.torn);
	}
	g_assert_false (lrg_anatomy_injure (body, "tail", 1.0, &track));
	g_assert_false (lrg_anatomy_injure (body, "head", 0.0, &track));
	g_assert_false (lrg_anatomy_injure (body, "head", (gdouble) NAN, &track));
}

static void
stage_came (LrgBleeding *self,
            guint        stage,
            gpointer     data)
{
	guint *last = data;

	g_assert_cmpuint (stage, ==, *last + 1);
	*last = stage;
}

static void
test_stages (void)
{
	g_autoptr(LrgBleeding) person = lrg_bleeding_new (75.0);
	LrgWoundTrack          track;
	LrgBleedingFlow        flow;
	guint                  stage = 1;
	gdouble                most = 0.0;
	gdouble                least = G_MAXDOUBLE;
	guint                  i;
	static const struct { gdouble loss, low, high; } rates[] = { { 0.10, 60.0, 90.0 }, { 0.25, 100.0, 120.0 }, { 0.35, 120.0, 140.0 }, { 0.45, 150.0, 200.0 } };

	memset (&track, 0, sizeof track);
	track.outcome = LRG_WOUND_OUTCOME_THROUGH;
	track.artery_radius = 0.0032;
	track.artery_opening = 2.0 * G_PI * 0.0032 * 0.0032;
	track.hole_in = track.hole_out = 0.004;
	lrg_bleeding_add_wound (person, &track);
	g_signal_connect (person, "stage", G_CALLBACK (stage_came), &stage);
	/* it comes in beats */
	for (i = 0; i < 120; i++)
	{
		lrg_bleeding_advance (person, 1.0 / 60.0);
		lrg_bleeding_get_flow (person, 0, &flow);
		most = MAX (most, flow.arterial);
		least = MIN (least, flow.arterial);
	}
	g_test_message ("the thigh's artery: %.0f to %.0f ml a minute", least * 6e7, most * 6e7);
	/* as the root of 120 by 80 */
	g_assert_cmpfloat (fabs (most / least - sqrt (120.0 / 80.0)), <, 0.05);
	for (i = 0; i < G_N_ELEMENTS (rates); i++)
	{
		while (lrg_bleeding_get_loss (person) < rates[i].loss)
			lrg_bleeding_advance (person, 0.1);
		/* put in, not worked out: no proof */
		g_test_message ("%.0f %% lost: %.0f beats a minute", 100.0 * rates[i].loss, lrg_bleeding_get_heart_rate (person));
		g_assert_cmpfloat (lrg_bleeding_get_heart_rate (person), >=, rates[i].low);
		g_assert_cmpfloat (lrg_bleeding_get_heart_rate (person), <=, rates[i].high);
	}
	g_assert_cmpuint (stage, ==, 4);
	/* it ends by itself, and the sum stays */
	lrg_bleeding_advance (person, 7200.0);
	lrg_bleeding_get_flow (person, 0, &flow);
	g_assert_cmpfloat (lrg_bleeding_get_volume (person), >, 0.0);
	g_assert_cmpfloat (fabs (5.25e-3 - lrg_bleeding_get_volume (person) - flow.lost), <, 1e-9);
	g_signal_handlers_disconnect_by_data (person, &stage);
	/* a hand on it helps, a transfusion too */
	lrg_bleeding_give (person, 1.0);
	g_assert_cmpfloat (lrg_bleeding_get_loss (person), ==, 0.0);
	lrg_bleeding_press (person, 0, 30000.0);
	lrg_bleeding_advance (person, 1.0);
	lrg_bleeding_get_flow (person, 0, &flow);
	g_assert_cmpfloat (flow.rate, ==, 0.0);
	lrg_bleeding_press (person, 0, 0.0);
	lrg_bleeding_dress (person, 0, 1.0);
	lrg_bleeding_advance (person, 1.0);
	lrg_bleeding_get_flow (person, 0, &flow);
	g_assert_cmpfloat (flow.rate, ==, 0.0);
}

/* Steps of 1 ms and of half a second come to the same. */
static void
test_steps (void)
{
	static const gdouble steps[] = { 0.001, 1.0 / 60.0, 0.5, 60.0 };
	gdouble              volume[4];
	guint                i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgBleeding) person = lrg_bleeding_new (75.0);
		LrgWoundTrack          track = arm_track ();
		gdouble                t;

		track.artery_radius = 0.0022;
		track.artery_opening = 1e-5;
		lrg_bleeding_add_wound (person, &track);
		for (t = 0.0; t < 60.0 - 1e-9; t += steps[i])
			lrg_bleeding_advance (person, steps[i]);
		volume[i] = lrg_bleeding_get_volume (person);
		g_test_message ("step %g s: %.2f ml lost", steps[i], 1e6 * (5.25e-3 - volume[i]));
	}
	for (i = 1; i < 4; i++)
		g_assert_cmpfloat (fabs (volume[i] - volume[0]), <, 0.03 * (5.25e-3 - volume[0]));
	{
		g_autoptr(LrgBleeding) person = lrg_bleeding_new (NAN);

		lrg_bleeding_advance (person, NAN);
		lrg_bleeding_advance (person, -1.0);
		lrg_bleeding_advance (person, INFINITY);
		lrg_bleeding_press (person, 7, NAN);
		g_assert_cmpfloat (lrg_bleeding_get_loss (person), ==, 0.0);
	}
}

static void
test_save (void)
{
	g_autoptr(LrgBleeding) a = lrg_bleeding_new (75.0);
	g_autoptr(LrgBleeding) b = lrg_bleeding_new (50.0);
	g_autoptr(GBytes)      bytes = NULL;
	g_autoptr(GError)      error = NULL;
	const LrgWoundTrack    track = arm_track ();
	LrgBleedingFlow        one;
	LrgBleedingFlow        two;
	gsize                  size;
	const guint8          *data;
	guint                  i;

	lrg_bleeding_add_wound (a, &track);
	lrg_bleeding_advance (a, 33.0);
	bytes = lrg_bleeding_save (a);
	g_assert_true (lrg_bleeding_load (b, bytes, &error));
	g_assert_no_error (error);
	lrg_bleeding_advance (a, 10.0);
	lrg_bleeding_advance (b, 10.0);
	lrg_bleeding_get_flow (a, 0, &one);
	lrg_bleeding_get_flow (b, 0, &two);
	g_assert_cmpfloat (one.rate, ==, two.rate);
	g_assert_cmpfloat (one.lost, ==, two.lost);
	g_assert_cmpstr (lrg_bleeding_get_track (b, 0)->region, ==, "upper-arm.L");
	g_assert_cmpfloat (lrg_bleeding_get_track (b, 0)->hole_out, ==, track.hole_out);
	/* broken ones change nothing */
	data = g_bytes_get_data (bytes, &size);
	g_test_message ("%" G_GSIZE_FORMAT " bytes a wound", size);
	for (i = 0; i < size; i += 7)
	{
		g_autofree guint8 *copy = g_memdup2 (data, size);
		g_autoptr(GBytes)  odd = NULL;

		copy[i] ^= 0xff;
		odd = g_bytes_new (copy, i % 2 == 0 ? size : i);
		(void) lrg_bleeding_load (b, odd, NULL);
		lrg_bleeding_advance (b, 0.1);
		g_assert_true (isfinite (lrg_bleeding_get_volume (b)));
	}
}

static void
count (LrgBleeding *self,
       guint        wound,
       guint       *n)
{
	(*n)++;
}

/* A wound that had stopped before a save has nothing new to tell after it. */
static void
test_save_stopped (void)
{
	g_autoptr(LrgBleeding) a = lrg_bleeding_new (75.0);
	g_autoptr(LrgBleeding) b = lrg_bleeding_new (75.0);
	g_autoptr(GBytes)      bytes = NULL;
	LrgWoundTrack          track = arm_track ();
	guint                  told[2] = { 0, 0 };
	guint                  i;

	track.artery_opening = 0.0;
	g_signal_connect (a, "stopped", G_CALLBACK (count), &told[0]);
	g_signal_connect (b, "stopped", G_CALLBACK (count), &told[1]);
	lrg_bleeding_add_wound (a, &track);
	for (i = 0; i < 100 && told[0] == 0; i++)
		lrg_bleeding_advance (a, 1e7);
	g_assert_cmpuint (told[0], ==, 1);
	bytes = lrg_bleeding_save (a);
	g_assert_true (lrg_bleeding_load (b, bytes, NULL));
	lrg_bleeding_advance (b, 0.1);
	g_assert_cmpuint (told[1], ==, 0);
	g_assert_cmpfloat (lrg_bleeding_get_volume (a), ==, lrg_bleeding_get_volume (b));
}

/* A body of more blood than any has, and a track whose whole numbers are none. */
static void
test_save_odd (void)
{
	g_autoptr(LrgBleeding) a = lrg_bleeding_new (75.0);
	g_autoptr(LrgBleeding) b = lrg_bleeding_new (75.0);
	const LrgWoundTrack    track = arm_track ();
	g_autoptr(GBytes)      bytes = NULL;
	guint8                *data;
	gsize                  size;
	const gdouble          huge = 1e30;
	const gdouble          own = (gdouble) track.garments_in;
	guint                  i;

	lrg_bleeding_add_wound (a, &track);
	bytes = lrg_bleeding_save (a);
	size = g_bytes_get_size (bytes);
	data = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
	/* how much there may be, and how much there is */
	memcpy (data + 8, &huge, sizeof huge);
	memcpy (data + 16, &huge, sizeof huge);
	{
		g_autoptr(GBytes) odd = g_bytes_new (data, size);

		g_assert_false (lrg_bleeding_load (b, odd, NULL));
	}
	g_free (data);
	/* every number of the track that is as large as that one, in turn */
	for (i = 32; i + sizeof huge <= size; i += 8)
	{
		gdouble was;

		data = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
		memcpy (&was, data + i, sizeof was);
		if (was == own)
		{
			g_autoptr(GBytes) odd = NULL;

			memcpy (data + i, &huge, sizeof huge);
			odd = g_bytes_new (data, size);
			if (lrg_bleeding_load (b, odd, NULL) && lrg_bleeding_get_n_wounds (b) > 0)
			{
				g_assert_cmpuint (lrg_bleeding_get_track (b, 0)->garments_in, <=, 65535);
				g_assert_cmpint (lrg_bleeding_get_track (b, 0)->stopped_by, <=, 65535);
				g_assert_cmpint (lrg_bleeding_get_track (b, 0)->bone_in, <=, 65535);
				g_assert_cmpint (lrg_bleeding_get_track (b, 0)->broke, <=, 1);
				g_assert_cmpint (lrg_bleeding_get_track (b, 0)->bone_hit, <=, 1);
				g_assert_cmpint (lrg_bleeding_get_track (b, 0)->trunk, <=, 1);
			}
		}
		g_free (data);
	}
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgWoundSettings)  project = lrg_wound_settings_new ();
	g_autoptr(LrgWoundSettings)  person = lrg_wound_settings_new ();
	g_autoptr(LrgWoundSettings)  nobody = NULL;
	g_autoptr(LrgWoundSettings)  all = NULL;
	g_autoptr(LrgWoundSettings)  again = lrg_wound_settings_new ();
	g_autoptr(GObject)           thing = g_object_new (G_TYPE_OBJECT, NULL);
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *text = NULL;
	g_autofree gchar            *text2 = NULL;
	g_auto(GStrv)                names = lrg_wound_settings_list_constants ();
	guint                        i;

	/* nobody says anything: nothing is on */
	nobody = lrg_wound_settings_new_resolved (thing, NULL, NULL, NULL);
	for (i = LRG_WOUND_PART_DROPS; i <= LRG_WOUND_PART_SMEARS; i++)
		g_assert_false (lrg_wound_settings_is_on (nobody, (LrgWoundPart) i));
	/* the parts switch it on, and have its constants */
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_ensure (thing), "wounds, bleeding: { factor: 2, seep: 1e-4 }", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_wound_settings_load_from_data (project, "name: game\nwounds:\n  pools: off\n  level: little\n  color: '#103018'\n  most-pools: 8\n", -1, &error));
	g_assert_no_error (error);
	lrg_wound_settings_set_switch (person, LRG_WOUND_PART_SOAKING, LRG_WOUND_SWITCH_OFF);
	lrg_wound_settings_set_level (person, LRG_WOUND_LEVEL_FULL);
	all = lrg_wound_settings_new_resolved (thing, person, NULL, project);
	g_assert_true (lrg_wound_settings_is_on (all, LRG_WOUND_PART_DROPS));
	g_assert_false (lrg_wound_settings_is_on (all, LRG_WOUND_PART_SOAKING));
	g_assert_false (lrg_wound_settings_is_on (all, LRG_WOUND_PART_POOLS));
	g_assert_cmpint (lrg_wound_settings_get_level (all), ==, LRG_WOUND_LEVEL_FULL);
	g_assert_cmpstr (lrg_wound_settings_get_color (all), ==, "#103018");
	g_assert_cmpfloat (lrg_wound_settings_get_constant (all, "seep"), ==, 1e-4);
	g_assert_cmpfloat (lrg_wound_settings_get_constant (NULL, "seep"), ==, 8e-5);
	lrg_wound_settings_set_level (all, LRG_WOUND_LEVEL_NONE);
	g_assert_true (lrg_wound_settings_is_on (all, LRG_WOUND_PART_DROPS));
	g_assert_false (lrg_wound_settings_is_shown (all, LRG_WOUND_PART_DROPS));
	/* there and back */
	text = lrg_wound_settings_to_data (project);
	g_assert_true (lrg_wound_settings_load_from_data (again, text, -1, &error));
	text2 = lrg_wound_settings_to_data (again);
	g_assert_cmpstr (text, ==, text2);
	/* what makes no sense changes nothing */
	g_assert_false (lrg_wound_settings_load_from_data (again, "wounds: {drops: off, pools: perhaps}", -1, &error));
	g_clear_error (&error);
	g_assert_false (lrg_wound_settings_load_from_data (again, "wounds: {color: reddish, drops: on}", -1, &error));
	g_clear_error (&error);
	g_free (text2);
	text2 = lrg_wound_settings_to_data (again);
	g_assert_cmpstr (text, ==, text2);
	/* it is divided by */
	lrg_wound_settings_set_constant (again, "solids", 0.0);
	g_assert_cmpfloat (lrg_wound_settings_get_constant (again, "solids"), >, 0.0);
	for (i = 0; names[i] != NULL; i++)
		g_assert_nonnull (lrg_wound_settings_describe_constant (names[i], NULL));
	g_assert_null (lrg_wound_settings_describe_constant ("colour", NULL));
}

/* What is only asked for: files, names, one's own rules. */
static void
test_rest (void)
{
	g_autoptr(LrgAnatomy)       body = NULL;
	g_autoptr(LrgOutfit)        outfit = NULL;
	g_autoptr(LrgBleeding)      person = lrg_bleeding_new (75.0);
	g_autoptr(LrgWoundSettings) mine = lrg_wound_settings_new ();
	g_autoptr(LrgWoundSettings) read = lrg_wound_settings_new ();
	g_autoptr(LrgWorld3D)       world = lrg_world3d_new ();
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *path = NULL;
	const LrgWoundTrack         track = arm_track ();
	LrgWoundTrack              *copy = lrg_wound_track_copy (&track);
	LrgBleedingFlow             slow;
	LrgBleedingFlow             fast;
	gint                        file = g_file_open_tmp ("lrg-wound-XXXXXX.yaml", &path, &error);

	g_assert_no_error (error);
	g_close (file, NULL);
	g_assert_cmpfloat (copy->hole_out, ==, track.hole_out);
	lrg_wound_track_free (copy);
	g_assert_cmpstr (g_quark_to_string (lrg_anatomy_error_quark ()), ==, "lrg-anatomy-error-quark");

	g_assert_true (g_file_set_contents (path, lrg_anatomy_get_default_data (), -1, &error));
	body = lrg_anatomy_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_anatomy_get_mass (body), ==, 75.0);
	g_assert_cmpfloat (fabs (lrg_anatomy_get_height (body) - 1.76), <, 1e-6);

	g_assert_true (g_file_set_contents (path, "worn:\n  - {name: coat, layers: wool 4 mm, covers: chest}\n", -1, &error));
	outfit = lrg_outfit_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_outfit_get_name (outfit, 0), ==, "coat");
	g_assert_null (lrg_outfit_get_name (outfit, 1));
	g_assert_cmpfloat (fabs (lrg_layers_get_wall (lrg_outfit_get_layers (outfit, 0)) - 0.004), <, 1e-6);

	/* twice as much seeps when somebody says so */
	lrg_bleeding_add_wound (person, &track);
	g_assert_cmpuint (lrg_bleeding_get_n_wounds (person), ==, 1);
	lrg_bleeding_advance (person, 0.01);
	lrg_bleeding_get_flow (person, 0, &slow);
	g_assert_true (lrg_wound_settings_set_constant (mine, "seep", 1.6e-4));
	g_assert_false (lrg_wound_settings_set_constant (mine, "seep", -1.0));
	g_assert_false (lrg_wound_settings_set_constant (mine, "nothing", 1.0));
	lrg_bleeding_set_settings (person, mine);
	lrg_bleeding_advance (person, 0.01);
	lrg_bleeding_get_flow (person, 0, &fast);
	g_assert_cmpfloat (fabs (fast.rate / slow.rate - 2.0), <, 0.01);
	g_assert_cmpuint (lrg_bleeding_get_stage (person), ==, 1);
	g_assert_cmpfloat (fabs (lrg_bleeding_get_pressure (person, TRUE) - 12400.0), <, 50.0);

	g_assert_true (lrg_wound_settings_set_color (mine, "dust"));
	g_assert_false (lrg_wound_settings_set_color (mine, "#12345"));
	g_assert_cmpstr (lrg_wound_settings_get_color (mine), ==, "dust");
	lrg_wound_settings_set_all (mine, LRG_WOUND_SWITCH_OFF);
	g_assert_cmpint (lrg_wound_settings_get_switch (mine, LRG_WOUND_PART_POOLS), ==, LRG_WOUND_SWITCH_OFF);
	{
		g_autofree gchar *text = lrg_wound_settings_to_data (mine);

		g_assert_true (g_file_set_contents (path, text, -1, &error));
		g_assert_true (lrg_wound_settings_load_from_file (read, path, &error));
		g_assert_cmpint (lrg_wound_settings_get_switch (read, LRG_WOUND_PART_SMEARS), ==, LRG_WOUND_SWITCH_OFF);
	}
	lrg_wound_settings_set_project_of (world, mine);
	lrg_wound_settings_set_level_of (world, read);
	g_assert_true (lrg_wound_settings_get_project_of (world) == mine);
	g_assert_true (lrg_wound_settings_get_level_of (world) == read);
	g_unlink (path);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/wound/gelatine", test_gelatine);
	g_test_add_func ("/wound/before", test_before);
	g_test_add_func ("/wound/ways", test_ways);
	g_test_add_func ("/wound/pose", test_pose);
	g_test_add_func ("/wound/odd", test_odd);
	g_test_add_func ("/wound/files", test_files);
	g_test_add_func ("/wound/pigs", test_pigs);
	g_test_add_func ("/wound/clotting", test_clotting);
	g_test_add_func ("/wound/blows", test_blows);
	g_test_add_func ("/wound/stages", test_stages);
	g_test_add_func ("/wound/steps", test_steps);
	g_test_add_func ("/wound/save", test_save);
	g_test_add_func ("/wound/save-stopped", test_save_stopped);
	g_test_add_func ("/wound/save-odd", test_save_odd);
	g_test_add_func ("/wound/settings", test_settings);
	g_test_add_func ("/wound/rest", test_rest);
	return g_test_run ();
}
