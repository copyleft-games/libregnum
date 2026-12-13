/* test-destruction-effects.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionEffects attached to a world of TestBox destructibles:
 * which requests a hit, a break, a blast and a collapse produce (and with
 * which material colours and sounds), the sound family table, decals
 * (oriented, capped oldest-first, mirrored into a decal set), particles
 * emitted, screen shake falling off with distance, replacing the default
 * handler, detaching, and the effect boxed type.
 */

#include "destruction-fixture.h"

static void
add (LrgDestructionWorld *w,
     TestBox             *b)
{
	g_assert_true (lrg_destruction_world_add (w, LRG_DESTRUCTIBLE (b), NULL));
	g_object_unref (b);
}

/* collect:
 * Appends every request to a GArray of LrgDestructionEffect. */
static void
collect (LrgDestructionEffects      *fx,
         const LrgDestructionEffect *e,
         gpointer                    user_data)
{
	g_array_append_val ((GArray *) user_data, *e);
}

/* find_kind:
 * The first collected request of @kind; aborts the test when there is
 * none. */
static const LrgDestructionEffect *
find_kind (GArray                   *a,
           LrgDestructionEffectKind  kind)
{
	guint i;

	for (i = 0; i < a->len; i++)
	{
		if (g_array_index (a, LrgDestructionEffect, i).kind == kind)
			return &g_array_index (a, LrgDestructionEffect, i);
	}
	g_error ("no effect of kind %d was requested", (gint) kind);
}

static void
test_sound_table (void)
{
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_GLASS, TRUE), ==, LRG_FOLEY_SHATTER_GLASS);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_GLASS, FALSE), ==, LRG_FOLEY_IMPACT_GLASS);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_WOOD, TRUE), ==, LRG_FOLEY_BREAK_WOOD);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_WOOD, FALSE), ==, LRG_FOLEY_IMPACT_WOOD);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_METAL, TRUE), ==, LRG_FOLEY_BREAK_METAL);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_METAL, FALSE), ==, LRG_FOLEY_IMPACT_METAL);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_STONE, TRUE), ==, LRG_FOLEY_BREAK_STONE);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_STONE, FALSE), ==, LRG_FOLEY_IMPACT_STONE);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_DIRT, FALSE), ==, LRG_FOLEY_FOOTSTEP_DIRT);
	g_assert_cmpint (lrg_destruction_sound_for (LRG_DESTRUCTION_SOUND_NONE, FALSE), ==, LRG_FOLEY_IMPACT_STONE);
}

static void
test_hit_that_holds (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(GArray) got = g_array_new (FALSE, FALSE, sizeof (LrgDestructionEffect));
	g_autoptr(LrgDamageEvent) hit = NULL;
	const gdouble mn[3] = { -1.0, 0.0, -1.0 };
	const gdouble mx[3] = { 1.0, 2.0, 1.0 };
	const gdouble at[3] = { 0.0, 2.0, 0.0 };
	const gdouble dn[3] = { 0.0, -1.0, 0.0 };
	const LrgDestructionEffect *e;
	guint8 dust[4];

	add (w, test_box_new ("wall", mn, mx, "brick"));
	lrg_destruction_effects_attach (fx, w);
	g_assert_true (lrg_destruction_effects_get_world (fx) == w);
	g_signal_connect (fx, "effect", G_CALLBACK (collect), got);

	/* a blow well under the wall's health: knock, puff, crack */
	hit = lrg_damage_event_new_impact (at, dn, 200.0, 20.0, 0.5);
	lrg_destruction_world_apply_damage (w, hit, NULL);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SOUND), ==, 1);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_DUST), ==, 1);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_CRACK), ==, 1);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SHARDS), ==, 0);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SHAKE), ==, 0);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, (LrgDestructionEffectKind) 99), ==, 0);

	e = find_kind (got, LRG_DESTRUCTION_EFFECT_SOUND);
	g_assert_cmpint (e->sound, ==, LRG_FOLEY_IMPACT_STONE);
	/* at the reported hit point, in the material's dust colour */
	e = find_kind (got, LRG_DESTRUCTION_EFFECT_DUST);
	g_assert_cmpfloat (e->position[1], ==, 2.0);
	lrg_destruction_material_get_dust_color (lrg_destructible_get_material (lrg_destruction_world_get_nth (w, 0)), dust);
	g_assert_cmpmem (e->color, 4, dust, 4);
	g_assert_cmpfloat (e->intensity, >, 0.0);
	g_assert_cmpfloat (e->intensity, <=, 1.0);
	/* the crack is a decal */
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 1);
	g_assert_nonnull (lrg_destruction_effects_get_decal (fx, 0));
	g_assert_null (lrg_destruction_effects_get_decal (fx, 1));
}

static void
test_break_and_blast (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(GArray) got = g_array_new (FALSE, FALSE, sizeof (LrgDestructionEffect));
	g_autoptr(LrgDamageEvent) blast = NULL;
	const gdouble mn[3] = { -0.5, 0.0, -0.5 };
	const gdouble mx[3] = { 0.5, 1.0, 0.5 };
	const gdouble mn2[3] = { 1.0, 0.0, -0.5 };
	const gdouble mx2[3] = { 2.0, 1.0, 0.5 };
	const gdouble at[3] = { 0.0, 0.5, 0.0 };
	guint sounds_explosion = 0;
	guint sounds_shatter = 0;
	guint i;

	add (w, test_box_new ("pane", mn, mx, "glass"));
	add (w, test_box_new ("crate", mn2, mx2, "wood"));
	lrg_destruction_effects_attach (fx, w);
	g_signal_connect (fx, "effect", G_CALLBACK (collect), got);

	/* one blast destroys both: per target dust + shards + break sound,
	 * scorch on the crate but not the glass; once per blast: boom + shake */
	blast = lrg_damage_event_new_explosion (at, 4.0, 1.0e9);
	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SHARDS), ==, 2);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SCORCH), ==, 1);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SHAKE), ==, 3);
	for (i = 0; i < got->len; i++)
	{
		const LrgDestructionEffect *e = &g_array_index (got, LrgDestructionEffect, i);

		if (e->kind != LRG_DESTRUCTION_EFFECT_SOUND)
			continue;
		if (e->sound == LRG_FOLEY_EXPLOSION)
			sounds_explosion++;
		if (e->sound == LRG_FOLEY_SHATTER_GLASS)
			sounds_shatter++;
	}
	g_assert_cmpuint (sounds_explosion, ==, 1);
	g_assert_cmpuint (sounds_shatter, ==, 1);
	/* both went to destroyed: a collapse each (sound + shake + dust) */
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SOUND), ==, 1 + 2 + 2);

	/* restoring is silent */
	g_array_set_size (got, 0);
	lrg_destruction_world_restore_all (w);
	g_assert_cmpuint (got->len, ==, 0);
}

static void
test_decals (void)
{
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(LrgDecalSet) set = lrg_decal_set_new ();
	g_autoptr(LrgDecalSet) other = lrg_decal_set_new ();
	LrgDestructionEffect e;
	LrgDecal *first = NULL;
	gfloat    bmin[3];
	gfloat    bmax[3];
	guint     i;

	g_object_set (fx, "max-decals", 3u, NULL);
	lrg_destruction_effects_set_decal_set (fx, set);
	memset (&e, 0, sizeof (e));
	e.kind = LRG_DESTRUCTION_EFFECT_CRACK;
	e.normal[0] = 1.0;    /* a wall facing +X */
	e.size = 0.5;
	e.intensity = 1.0;
	for (i = 0; i < 5; i++)
	{
		e.position[1] = (gdouble) i;
		lrg_destruction_effects_request (fx, &e);
		if (i == 2)
			first = lrg_destruction_effects_get_decal (fx, 0);
	}
	/* capped, oldest first; the set holds the same three */
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 3);
	g_assert_cmpuint (lrg_decal_set_get_count (set), ==, 3);
	g_assert_true (lrg_destruction_effects_get_decal (fx, 0) != first);
	/* the decal faces the wall: thin along X (projection depth) */
	lrg_decal_get_world_bounds (lrg_destruction_effects_get_decal (fx, 2), bmin, bmax);
	g_assert_cmpfloat (bmax[0] - bmin[0], <, bmax[1] - bmin[1]);
	g_assert_cmpfloat_with_epsilon ((bmin[1] + bmax[1]) * 0.5f, 4.0f, 1e-4f);

	/* moving to another set moves the decals */
	lrg_destruction_effects_set_decal_set (fx, other);
	g_assert_cmpuint (lrg_decal_set_get_count (set), ==, 0);
	g_assert_cmpuint (lrg_decal_set_get_count (other), ==, 3);
	/* lowering the cap drops the oldest */
	g_object_set (fx, "max-decals", 1u, NULL);
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 1);
	g_assert_cmpuint (lrg_decal_set_get_count (other), ==, 1);
	/* clear removes decals and counters */
	lrg_destruction_effects_clear (fx);
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 0);
	g_assert_cmpuint (lrg_decal_set_get_count (other), ==, 0);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_CRACK), ==, 0);
	/* 0 = no decals */
	g_object_set (fx, "max-decals", 0u, NULL);
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 0);
	lrg_destruction_effects_set_decal_set (fx, NULL);
}

static void
test_particles_and_shake (void)
{
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(LrgParticleSystem) dust = lrg_particle_system_new (512);
	g_autoptr(LrgParticleEmitter) emitter = lrg_particle_emitter_new ();
	g_autoptr(LrgScreenShake) shake = lrg_screen_shake_new ();
	LrgDestructionEffect e;
	const gdouble near[3] = { 0.0, 0.0, 0.0 };
	gfloat r;
	gfloat g;
	gfloat b;
	gfloat a;
	gfloat t_near;

	lrg_particle_system_add_emitter (dust, emitter);
	lrg_destruction_effects_set_dust_particles (fx, dust);
	lrg_destruction_effects_set_shard_particles (fx, NULL);   /* shards fall back to dust */
	lrg_destruction_effects_set_screen_shake (fx, shake);
	lrg_destruction_effects_set_listener (fx, near);

	memset (&e, 0, sizeof (e));
	e.kind = LRG_DESTRUCTION_EFFECT_DUST;
	e.intensity = 1.0;
	e.color[0] = 255;
	e.color[3] = 255;
	lrg_particle_emitter_set_start_color (emitter, 0.25f, 0.5f, 0.75f, 1.0f);
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (lrg_particle_system_get_active_count (dust), >, 0);
	/* the burst was coloured, then the game's emitter colours came back */
	lrg_particle_emitter_get_start_color (emitter, &r, &g, &b, &a);
	g_assert_cmpfloat (r, ==, 0.25f);
	g_assert_cmpfloat (g, ==, 0.5f);
	g_assert_cmpfloat (b, ==, 0.75f);
	e.kind = LRG_DESTRUCTION_EFFECT_SHARDS;
	lrg_destruction_effects_request (fx, &e);

	/* shake: full at the listener, less far away, none past the range */
	e.kind = LRG_DESTRUCTION_EFFECT_SHAKE;
	e.intensity = 0.5;
	lrg_destruction_effects_request (fx, &e);
	t_near = lrg_screen_shake_get_trauma (shake);
	g_assert_cmpfloat_with_epsilon (t_near, 0.5f, 1e-5f);
	lrg_screen_shake_set_trauma (shake, 0.0f);
	e.position[0] = 30.0;    /* half the 60 m range */
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpfloat_with_epsilon (lrg_screen_shake_get_trauma (shake), 0.25f, 1e-5f);
	lrg_screen_shake_set_trauma (shake, 0.0f);
	e.position[0] = 100.0;
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpfloat (lrg_screen_shake_get_trauma (shake), ==, 0.0f);
	/* no listener: no falloff */
	lrg_destruction_effects_set_listener (fx, NULL);
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpfloat_with_epsilon (lrg_screen_shake_get_trauma (shake), 0.5f, 1e-5f);

	/* sounds without an audio device are counted, not played */
	e.kind = LRG_DESTRUCTION_EFFECT_SOUND;
	e.sound = LRG_FOLEY_EXPLOSION;
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SOUND), ==, 1);
	g_object_set (fx, "sound-enabled", FALSE, "sound-volume", 0.5, "range", 0.0, NULL);
	lrg_destruction_effects_request (fx, &e);
	/* unknown kinds are ignored */
	e.kind = (LrgDestructionEffectKind) 50;
	lrg_destruction_effects_request (fx, &e);
}

static void
stop_default (LrgDestructionEffects      *fx,
              const LrgDestructionEffect *e,
              gpointer                    user_data)
{
	g_signal_stop_emission_by_name (fx, "effect");
}

static void
test_replace_default (void)
{
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	LrgDestructionEffect e;

	/* a handler that stops the emission replaces the built-in effect */
	g_signal_connect (fx, "effect", G_CALLBACK (stop_default), NULL);
	memset (&e, 0, sizeof (e));
	e.kind = LRG_DESTRUCTION_EFFECT_CRACK;
	e.normal[1] = 1.0;
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (lrg_destruction_effects_get_decal_count (fx), ==, 0);
	/* still counted */
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_CRACK), ==, 1);
}

static void
test_detach (void)
{
	g_autoptr(LrgDestructionWorld) w = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionWorld) w2 = lrg_destruction_world_new ();
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion ((gdouble[3]) { 0, 0, 0 }, 2.0, 1e9);
	const gdouble mn[3] = { -0.5, -0.5, -0.5 };
	const gdouble mx[3] = { 0.5, 0.5, 0.5 };

	add (w, test_box_new ("a", mn, mx, NULL));
	lrg_destruction_effects_attach (fx, w);
	lrg_destruction_effects_attach (fx, w);   /* again: a no-op */
	lrg_destruction_effects_attach (fx, w2);  /* switching worlds detaches the first */
	lrg_destruction_world_apply_damage (w, blast, NULL);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_SHAKE), ==, 0);
	lrg_destruction_effects_detach (fx);
	g_assert_null (lrg_destruction_effects_get_world (fx));
	lrg_destruction_effects_detach (fx);
}

static void
test_preload_sounds (void)
{
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	gint64 deadline;

	/* disposing while the worker synthesizes is safe (it stops early) */
	{
		LrgDestructionEffects *quick = lrg_destruction_effects_new ();

		lrg_destruction_effects_preload_sounds (quick);
		g_object_unref (quick);
	}

	g_assert_false (lrg_destruction_effects_get_sounds_ready (fx));
	/* under valgrind the synthesis is ~50x slower: only check that it runs */
	lrg_destruction_effects_preload_sounds (fx);
	lrg_destruction_effects_preload_sounds (fx);   /* a no-op while running */
	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
		return;
	deadline = g_get_monotonic_time () + 60 * G_TIME_SPAN_SECOND;
	while (!lrg_destruction_effects_get_sounds_ready (fx) && g_get_monotonic_time () < deadline)
		g_usleep (10 * 1000);
	g_assert_true (lrg_destruction_effects_get_sounds_ready (fx));
	lrg_destruction_effects_preload_sounds (fx);   /* a no-op when done */
}

static void
count_effects (LrgDestructionEffects      *fx,
               const LrgDestructionEffect *e,
               gpointer                    user_data)
{
	GArray *got = user_data;

	g_array_append_val (got, *e);
}

static void
test_non_finite_and_dispose (void)
{
	g_autoptr(LrgDestructionEffects) fx = lrg_destruction_effects_new ();
	g_autoptr(GArray) got = g_array_new (FALSE, FALSE, sizeof (LrgDestructionEffect));
	LrgDestructionEffect e;

	g_signal_connect (fx, "effect", G_CALLBACK (count_effects), got);
	memset (&e, 0, sizeof (e));
	e.kind = LRG_DESTRUCTION_EFFECT_DUST;
	/* nowhere: dropped, not counted */
	e.position[0] = NAN;
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (got->len, ==, 0);
	g_assert_cmpuint (lrg_destruction_effects_get_count (fx, LRG_DESTRUCTION_EFFECT_DUST), ==, 0);
	/* a NaN strength and normal become 0 and up */
	e.position[0] = 1.0;
	e.intensity = NAN;
	e.size = INFINITY;
	e.normal[0] = NAN;
	lrg_destruction_effects_request (fx, &e);
	g_assert_cmpuint (got->len, ==, 1);
	g_assert_cmpfloat (g_array_index (got, LrgDestructionEffect, 0).intensity, ==, 0.0);
	g_assert_cmpfloat (g_array_index (got, LrgDestructionEffect, 0).size, ==, 0.0);
	g_assert_cmpfloat (g_array_index (got, LrgDestructionEffect, 0).normal[1], ==, 1.0);

	/* every call is safe after dispose */
	g_object_run_dispose (G_OBJECT (fx));
	lrg_destruction_effects_preload_sounds (fx);
	g_assert_false (lrg_destruction_effects_get_sounds_ready (fx));
	e.kind = LRG_DESTRUCTION_EFFECT_SOUND;
	e.intensity = 1.0;
	lrg_destruction_effects_request (fx, &e);
}

static void
test_boxed (void)
{
	LrgDestructionEffect  e;
	LrgDestructionEffect *c;

	memset (&e, 0, sizeof (e));
	e.kind = LRG_DESTRUCTION_EFFECT_SCORCH;
	e.size = 3.0;
	c = lrg_destruction_effect_copy (&e);
	g_assert_cmpint (c->kind, ==, LRG_DESTRUCTION_EFFECT_SCORCH);
	g_assert_cmpfloat (c->size, ==, 3.0);
	lrg_destruction_effect_free (c);
	c = g_boxed_copy (LRG_TYPE_DESTRUCTION_EFFECT, &e);
	g_boxed_free (LRG_TYPE_DESTRUCTION_EFFECT, c);
	lrg_destruction_effect_free (NULL);
}

int
main (int   argc,
      char *argv[])
{
	int ret;

	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/effects/sound-table", test_sound_table);
	g_test_add_func ("/destruction/effects/hit-that-holds", test_hit_that_holds);
	g_test_add_func ("/destruction/effects/break-and-blast", test_break_and_blast);
	g_test_add_func ("/destruction/effects/decals", test_decals);
	g_test_add_func ("/destruction/effects/particles-and-shake", test_particles_and_shake);
	g_test_add_func ("/destruction/effects/replace-default", test_replace_default);
	g_test_add_func ("/destruction/effects/detach", test_detach);
	g_test_add_func ("/destruction/effects/preload-sounds", test_preload_sounds);
	g_test_add_func ("/destruction/effects/non-finite-and-dispose", test_non_finite_and_dispose);
	g_test_add_func ("/destruction/effects/boxed", test_boxed);

	ret = g_test_run ();
	test_box_log_free ();
	return ret;
}
