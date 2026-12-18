/* test-weapon-damage.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWeaponDamage (presets, validation, deterministic pellet spread,
 * damage events, tracing, firing at a destruction world) and the weapon
 * hooks of the shooter templates: with a destruction world set, firing
 * queues the weapon's events and damages what stands in front; without
 * one nothing changes; step-destruction off leaves the world unstepped.
 * Everything runs headless: the templates' fire and fixed-update
 * handlers are called directly.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

/* ==========================================================================
 * Fixtures
 * ========================================================================== */

/* wall_mesh:
 * A 4 x 3 x 0.3 m brick wall standing on y = 0, centred on x, its near
 * face at z = @z - 0.15. */
static LrgDestructibleMesh *
wall_mesh (const gchar *id,
           gfloat       z)
{
	g_autoptr(LrgFracture)            f = lrg_fracture_new ();
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	LrgDestructibleMesh              *mesh = lrg_destructible_mesh_new (id);
	const gfloat                      half[3] = { 2.0f, 1.5f, 0.15f };
	gfloat                            m[16];

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", 24, "seed", 3, "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.3f, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	lrg_math3d_identity (m);
	m[13] = 1.5f;
	m[14] = z;
	g_assert_cmpuint (lrg_destructible_mesh_add_part (mesh, f, brick, m, NULL), ==, 0);
	return mesh;
}

/* A destruction world (with or without physics) holding one wall. */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *world;
	LrgDestructibleMesh *wall;
} Scene;

static void
scene_init (Scene    *s,
            gboolean  physics,
            gfloat    wall_z)
{
	memset (s, 0, sizeof *s);
	s->world = lrg_destruction_world_new ();
	if (physics)
	{
		const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		guint        ground;

		s->dynamics = lrg_dynamics_world_new ();
		g_assert_true (lrg_dynamics_world_add_plane (s->dynamics, up, 0.0f, &ground, NULL));
		lrg_destruction_world_set_dynamics (s->world, s->dynamics);
	}
	s->wall = wall_mesh ("wall", wall_z);
	g_assert_true (lrg_destruction_world_add (s->world, LRG_DESTRUCTIBLE (s->wall), NULL));
}

static void
scene_clear (Scene *s)
{
	g_clear_object (&s->world);
	g_clear_object (&s->wall);
	g_clear_object (&s->dynamics);
}

/* collect_event:
 * An environment-hit handler: keeps a copy of every event. */
static void
collect_event (GObject              *template,
               const LrgDamageEvent *event,
               gpointer              user_data)
{
	g_ptr_array_add ((GPtrArray *) user_data, lrg_damage_event_copy (event));
}

/* count_signal:
 * Counts emissions; connected swapped, so the counter comes first
 * whatever arguments the signal has. */
static void
count_signal (gpointer user_data)
{
	(*(guint *) user_data)++;
}

static GPtrArray *
event_list (void)
{
	return g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
}

/* ==========================================================================
 * LrgWeaponDamage
 * ========================================================================== */

/* Presets: every listed name gives a valid weapon with the documented
 * muzzle energies; unknown names fail. */
static void
test_presets (void)
{
	const gchar * const       *names = lrg_weapon_damage_list_presets ();
	g_autoptr(LrgWeaponDamage) fallback = lrg_weapon_damage_new ();
	g_autoptr(LrgWeaponDamage) pistol = lrg_weapon_damage_new_preset ("pistol", NULL);
	g_autoptr(LrgWeaponDamage) rifle = lrg_weapon_damage_new_preset ("rifle", NULL);
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage) grenade = lrg_weapon_damage_new_preset ("grenade", NULL);
	g_autoptr(LrgWeaponDamage) melee = lrg_weapon_damage_new_preset ("melee", NULL);
	g_autoptr(LrgWeaponDamage) copy = NULL;
	g_autoptr(GError)          error = NULL;
	guint                      n;

	for (n = 0; names[n] != NULL; n++)
	{
		g_autoptr(LrgWeaponDamage) w = lrg_weapon_damage_new_preset (names[n], &error);

		g_assert_no_error (error);
		g_assert_nonnull (w);
		g_assert_true (lrg_weapon_damage_validate (w, &error));
		g_assert_no_error (error);
	}
	g_assert_cmpuint (n, ==, 6);
	g_assert_true (g_type_is_a (LRG_TYPE_WEAPON_DAMAGE, G_TYPE_BOXED));

	/* muzzle energies E = m v^2 / 2 and momenta p = m v of the loads */
	g_assert_cmpint (pistol->kind, ==, LRG_DAMAGE_KIND_PROJECTILE);
	g_assert_cmpfloat_with_epsilon (pistol->energy, 0.5 * 0.008 * 360.0 * 360.0, 1.0);
	g_assert_cmpfloat_with_epsilon (pistol->impulse, 0.008 * 360.0, 0.05);
	g_assert_cmpfloat_with_epsilon (rifle->energy, 0.5 * 0.0095 * 833.0 * 833.0, 10.0);
	g_assert_cmpfloat_with_epsilon (rifle->impulse, 0.0095 * 833.0, 0.05);
	g_assert_cmpfloat (rifle->penetration, >, pistol->penetration);
	g_assert_cmpuint (shotgun->pellets, ==, 9);
	g_assert_cmpfloat_with_epsilon (shotgun->energy, 0.5 * 0.0035 * 400.0 * 400.0, 1.0);
	g_assert_cmpfloat (shotgun->spread, >, 0.0);
	g_assert_cmpint (rocket->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpint (rocket->type, ==, LRG_DAMAGE_TYPE_BLAST);
	g_assert_cmpfloat_with_epsilon (rocket->energy, 4.184e6, 1.0);
	g_assert_cmpfloat_with_epsilon (rocket->impulse, sqrt (2.0 * rocket->energy), 1.0);
	g_assert_cmpint (grenade->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpfloat (grenade->energy, <, rocket->energy);
	g_assert_cmpint (melee->kind, ==, LRG_DAMAGE_KIND_IMPACT);
	g_assert_cmpfloat_with_epsilon (melee->energy, 0.5 * 4.5 * 81.0, 1.0);

	/* the default is the rifle; copies are equal, different presets not */
	g_assert_true (lrg_weapon_damage_equal (fallback, rifle));
	copy = lrg_weapon_damage_copy (rocket);
	g_assert_true (lrg_weapon_damage_equal (copy, rocket));
	copy->pellets = 2;
	g_assert_false (lrg_weapon_damage_equal (copy, rocket));
	g_assert_false (lrg_weapon_damage_equal (pistol, rifle));
	lrg_weapon_damage_free (NULL);

	g_assert_null (lrg_weapon_damage_new_preset ("railgun", &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_null (lrg_weapon_damage_new_preset (NULL, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
}

/* Validation refuses every field out of range. */
static void
test_validate (void)
{
	g_autoptr(LrgWeaponDamage) good = lrg_weapon_damage_new_preset ("shotgun", NULL);
	guint                      i;

	for (i = 0; i < 12; i++)
	{
		g_autoptr(LrgWeaponDamage) w = lrg_weapon_damage_copy (good);
		g_autoptr(GError)          error = NULL;

		switch (i)
		{
		case 0: w->kind = LRG_DAMAGE_KIND_CRUSH; break;
		case 1: w->type = (LrgDamageType) 99; break;
		case 2: w->falloff = (LrgDamageFalloff) -1; break;
		case 3: w->energy = -1.0; break;
		case 4: w->impulse = NAN; break;
		case 5: w->radius = 0.0; break;
		case 6: w->range = -5.0; break;
		case 7: w->penetration = -0.1; break;
		case 8: w->pellets = 0; break;
		case 9: w->pellets = LRG_WEAPON_DAMAGE_MAX_PELLETS + 1; break;
		case 10: w->spread = -0.1; break;
		default: w->spread = 2.0; break;
		}
		g_assert_false (lrg_weapon_damage_validate (w, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
		/* and such a weapon makes no events */
		{
			const gdouble o[3] = { 0.0, 0.0, 0.0 };
			const gdouble d[3] = { 0.0, 0.0, 1.0 };

			g_assert_null (lrg_weapon_damage_make_events (w, o, d, 1, 0));
		}
	}
}

/* Pellets: unit directions inside the cone, the same bits for the same
 * seed, other directions for another seed or pellet. */
static void
test_pellets (void)
{
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(LrgWeaponDamage) rifle = lrg_weapon_damage_new_preset ("rifle", NULL);
	const gdouble              aims[4][3] = { { 0.0, 0.0, 1.0 }, { 3.0, 0.0, 0.0 }, { 0.0, -1.0, 0.0 },
	                                          { 1.0, 2.0, -0.5 } };
	const gdouble              zero[3] = { 0.0, 0.0, 0.0 };
	gdouble                    out[3];
	guint                      a;
	guint                      p;

	for (a = 0; a < 4; a++)
	{
		gdouble len = sqrt (aims[a][0] * aims[a][0] + aims[a][1] * aims[a][1] + aims[a][2] * aims[a][2]);
		gdouble first[3] = { 0.0, 0.0, 0.0 };
		guint   distinct = 0;

		for (p = 0; p < shotgun->pellets; p++)
		{
			gdouble again[3];
			gdouble other[3];
			gdouble dot;

			g_assert_true (lrg_weapon_damage_get_pellet_direction (shotgun, aims[a], 42, p, out));
			g_assert_cmpfloat_with_epsilon (out[0] * out[0] + out[1] * out[1] + out[2] * out[2], 1.0, 1e-12);
			/* inside the cone: the angle to the aim line is at most the spread */
			dot = (out[0] * aims[a][0] + out[1] * aims[a][1] + out[2] * aims[a][2]) / len;
			g_assert_cmpfloat (dot, >=, cos (shotgun->spread) - 1e-9);
			/* bit for bit the same again */
			g_assert_true (lrg_weapon_damage_get_pellet_direction (shotgun, aims[a], 42, p, again));
			g_assert_cmpmem (out, sizeof out, again, sizeof again);
			/* another seed: another direction */
			g_assert_true (lrg_weapon_damage_get_pellet_direction (shotgun, aims[a], 43, p, other));
			g_assert_true (memcmp (out, other, sizeof out) != 0);
			if (p == 0)
				memcpy (first, out, sizeof first);
			else if (memcmp (first, out, sizeof first) != 0)
				distinct++;
		}
		g_assert_cmpuint (distinct, ==, shotgun->pellets - 1);

		/* no spread: the normalised aim line */
		g_assert_true (lrg_weapon_damage_get_pellet_direction (rifle, aims[a], 7, 0, out));
		g_assert_cmpfloat_with_epsilon (out[0], aims[a][0] / len, 1e-12);
		g_assert_cmpfloat_with_epsilon (out[1], aims[a][1] / len, 1e-12);
		g_assert_cmpfloat_with_epsilon (out[2], aims[a][2] / len, 1e-12);
	}
	g_assert_false (lrg_weapon_damage_get_pellet_direction (shotgun, zero, 1, 0, out));
	g_assert_cmpfloat (out[0], ==, 0.0);
}

/* Events made without a world: fields, pellet count, determinism. */
static void
test_make_events (void)
{
	g_autoptr(LrgWeaponDamage) rifle = lrg_weapon_damage_new_preset ("rifle", NULL);
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage) melee = lrg_weapon_damage_new_preset ("melee", NULL);
	const gdouble              origin[3] = { 1.0, 2.0, 3.0 };
	const gdouble              aim[3] = { 0.0, 0.0, 2.0 };
	const gdouble              zero[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(GPtrArray)       a = NULL;
	g_autoptr(GPtrArray)       b = NULL;
	g_autoptr(GPtrArray)       c = NULL;
	g_autoptr(GPtrArray)       r = NULL;
	g_autoptr(GPtrArray)       m = NULL;
	const LrgDamageEvent      *ev;
	guint                      i;

	/* a rifle shot: one projectile event over the whole range */
	a = lrg_weapon_damage_make_events (rifle, origin, aim, 5, 77);
	g_assert_nonnull (a);
	g_assert_cmpuint (a->len, ==, 1);
	ev = g_ptr_array_index (a, 0);
	g_assert_true (lrg_damage_event_validate (ev, NULL));
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_PROJECTILE);
	g_assert_cmpint (ev->type, ==, LRG_DAMAGE_TYPE_PIERCE);
	g_assert_cmpint (ev->falloff, ==, LRG_DAMAGE_FALLOFF_CONSTANT);
	g_assert_cmpfloat (ev->position[0], ==, 1.0);
	g_assert_cmpfloat (ev->position[1], ==, 2.0);
	g_assert_cmpfloat (ev->position[2], ==, 3.0);
	g_assert_cmpfloat (ev->direction[2], ==, 1.0);
	g_assert_cmpfloat (ev->energy, ==, rifle->energy);
	g_assert_cmpfloat (ev->impulse, ==, rifle->impulse);
	g_assert_cmpfloat (ev->radius, ==, rifle->radius);
	g_assert_cmpfloat (ev->length, ==, rifle->range);
	g_assert_cmpuint (ev->instigator, ==, 77);
	g_clear_pointer (&a, g_ptr_array_unref);

	/* a shotgun shell: nine events, each its own direction and seed, and
	 * the same bytes for the same seed */
	a = lrg_weapon_damage_make_events (shotgun, origin, aim, 9, 1);
	b = lrg_weapon_damage_make_events (shotgun, origin, aim, 9, 1);
	c = lrg_weapon_damage_make_events (shotgun, origin, aim, 10, 1);
	g_assert_cmpuint (a->len, ==, 9);
	g_assert_cmpuint (b->len, ==, 9);
	g_assert_cmpuint (c->len, ==, 9);
	for (i = 0; i < a->len; i++)
	{
		const LrgDamageEvent *ea = g_ptr_array_index (a, i);
		const LrgDamageEvent *eb = g_ptr_array_index (b, i);
		const LrgDamageEvent *ec = g_ptr_array_index (c, i);
		g_autoptr(GBytes)     ba = lrg_damage_event_to_bytes (ea);
		g_autoptr(GBytes)     bb = lrg_damage_event_to_bytes (eb);

		g_assert_true (lrg_damage_event_validate (ea, NULL));
		g_assert_true (lrg_damage_event_equal (ea, eb));
		g_assert_true (g_bytes_equal (ba, bb));
		g_assert_false (lrg_damage_event_equal (ea, ec));
		g_assert_cmpfloat (ea->energy, ==, shotgun->energy);
		if (i > 0)
		{
			const LrgDamageEvent *prev = g_ptr_array_index (a, i - 1);

			g_assert_true (memcmp (prev->direction, ea->direction, sizeof ea->direction) != 0);
			g_assert_cmpuint (prev->seed, !=, ea->seed);
		}
	}

	/* a rocket and a blow: centred on the origin */
	r = lrg_weapon_damage_make_events (rocket, origin, aim, 1, 0);
	g_assert_cmpuint (r->len, ==, 1);
	ev = g_ptr_array_index (r, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpint (ev->falloff, ==, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE);
	g_assert_cmpfloat (ev->position[2], ==, 3.0);
	g_assert_cmpfloat (ev->length, ==, 0.0);
	g_assert_cmpfloat (ev->radius, ==, rocket->radius);
	m = lrg_weapon_damage_make_events (melee, origin, aim, 1, 0);
	g_assert_cmpuint (m->len, ==, 1);
	ev = g_ptr_array_index (m, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_IMPACT);
	g_assert_cmpfloat (ev->position[0], ==, 1.0);

	g_assert_null (lrg_weapon_damage_make_events (rifle, origin, zero, 1, 0));
}

/* Tracing: the wall's near face, with and without physics; misses. */
static void
test_trace (void)
{
	const gdouble origin[3] = { 0.0, 1.5, 0.0 };
	const gdouble ahead[3] = { 0.0, 0.0, 1.0 };
	const gdouble aside[3] = { 1.0, 0.0, 0.0 };
	const gdouble down[3] = { 0.0, -1.0, 0.0 };
	const gdouble zero[3] = { 0.0, 0.0, 0.0 };
	guint         physics;

	for (physics = 0; physics < 2; physics++)
	{
		Scene   s;
		gdouble d = -1.0;

		scene_init (&s, physics != 0, 5.0f);
		g_assert_true (lrg_weapon_damage_trace (s.world, origin, ahead, 100.0, &d));
		g_assert_cmpfloat_with_epsilon (d, 4.85, 0.01);
		/* too short a reach, another way, a bad ray */
		g_assert_false (lrg_weapon_damage_trace (s.world, origin, ahead, 4.0, &d));
		g_assert_false (lrg_weapon_damage_trace (s.world, origin, aside, 100.0, &d));
		g_assert_false (lrg_weapon_damage_trace (s.world, origin, zero, 100.0, &d));
		g_assert_false (lrg_weapon_damage_trace (s.world, origin, ahead, 0.0, &d));
		g_assert_true (lrg_weapon_damage_trace (s.world, origin, ahead, 100.0, NULL));
		/* with physics the ground is hit too; without it nothing is there */
		g_assert_cmpint (lrg_weapon_damage_trace (s.world, origin, down, 100.0, &d), ==, physics != 0);
		if (physics != 0)
			g_assert_cmpfloat_with_epsilon (d, 1.5, 0.01);
		scene_clear (&s);
	}
}

/* Firing: where each kind of weapon puts its events, the queue, the
 * scale, errors. */
static void
test_fire (void)
{
	g_autoptr(LrgWeaponDamage) rifle = lrg_weapon_damage_new_preset ("rifle", NULL);
	g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage) melee = lrg_weapon_damage_new_preset ("melee", NULL);
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(GError)          error = NULL;
	const gdouble              origin[3] = { 0.0, 1.5, 0.0 };
	const gdouble              near_wall[3] = { 0.0, 1.5, 3.5 };
	const gdouble              ahead[3] = { 0.0, 0.0, 1.0 };
	const gdouble              away[3] = { 0.0, 0.0, -1.0 };
	const gdouble              zero[3] = { 0.0, 0.0, 0.0 };
	const LrgDamageEvent      *ev;
	GPtrArray                 *events;
	Scene                      s;

	scene_init (&s, FALSE, 5.0f);

	/* a rocket explodes on the wall's face */
	events = lrg_weapon_damage_fire (rocket, s.world, origin, ahead, 1.0, 1, 9, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (events->len, ==, 1);
	ev = g_ptr_array_index (events, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpfloat_with_epsilon (ev->position[2], 4.85, 0.01);
	g_assert_cmpfloat_with_epsilon (ev->position[1], 1.5, 1e-9);
	g_assert_cmpuint (ev->instigator, ==, 9);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	g_ptr_array_unref (events);

	/* fired away from everything it goes off at the end of its range */
	events = lrg_weapon_damage_fire (rocket, s.world, origin, away, 1.0, 2, 0, &error);
	g_assert_cmpuint (events->len, ==, 1);
	ev = g_ptr_array_index (events, 0);
	g_assert_cmpfloat_with_epsilon (ev->position[2], -rocket->range, 1e-6);
	g_ptr_array_unref (events);

	/* a bullet: from one radius before the face to the penetration
	 * depth behind it; the whole range when it meets nothing */
	events = lrg_weapon_damage_fire (rifle, s.world, origin, ahead, 1.0, 3, 0, &error);
	g_assert_cmpuint (events->len, ==, 1);
	ev = g_ptr_array_index (events, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_PROJECTILE);
	g_assert_cmpfloat_with_epsilon (ev->position[2], 4.85 - rifle->radius, 0.01);
	g_assert_cmpfloat_with_epsilon (ev->length, rifle->radius + rifle->penetration, 0.01);
	g_ptr_array_unref (events);
	events = lrg_weapon_damage_fire (rifle, s.world, origin, away, 1.0, 4, 0, &error);
	ev = g_ptr_array_index (events, 0);
	g_assert_cmpfloat (ev->position[2], ==, 0.0);
	g_assert_cmpfloat (ev->length, ==, rifle->range);
	g_ptr_array_unref (events);

	/* a blow only lands within its reach */
	events = lrg_weapon_damage_fire (melee, s.world, origin, ahead, 1.0, 5, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (events->len, ==, 0);
	g_ptr_array_unref (events);
	events = lrg_weapon_damage_fire (melee, s.world, near_wall, ahead, 1.0, 6, 0, &error);
	g_assert_cmpuint (events->len, ==, 1);
	ev = g_ptr_array_index (events, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_IMPACT);
	g_assert_cmpfloat_with_epsilon (ev->position[2], 4.85, 0.01);
	g_ptr_array_unref (events);

	/* nine pellets, nine events */
	events = lrg_weapon_damage_fire (shotgun, s.world, origin, ahead, 1.0, 7, 0, &error);
	g_assert_cmpuint (events->len, ==, 9);
	g_ptr_array_unref (events);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1 + 1 + 1 + 1 + 0 + 1 + 9);

	/* errors queue nothing */
	g_assert_null (lrg_weapon_damage_fire (rifle, s.world, origin, zero, 1.0, 8, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_weapon_damage_fire (rifle, s.world, origin, ahead, 0.0, 8, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	rifle->range = -1.0;
	g_assert_null (lrg_weapon_damage_fire (rifle, s.world, origin, ahead, 1.0, 8, 0, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 14);
	scene_clear (&s);
}

/* Two worlds fired at with the same shots have the same checksum after
 * the same steps. */
static void
test_fire_deterministic (void)
{
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	const gdouble              origin[3] = { 0.3, 1.2, 0.0 };
	const gdouble              ahead[3] = { 0.05, 0.02, 1.0 };
	guint64                    sums[2];
	guint                      run;

	/* buckshot that actually chips brick */
	shotgun->energy = 60.0e3;
	for (run = 0; run < 2; run++)
	{
		Scene s;
		guint i;

		scene_init (&s, TRUE, 5.0f);
		for (i = 0; i < 60; i++)
		{
			if (i % 20 == 0)
			{
				g_autoptr(GPtrArray) events = lrg_weapon_damage_fire (i == 40 ? rocket : shotgun, s.world, origin,
				                                                      ahead, 1.0, 100 + i, 1, NULL);

				g_assert_nonnull (events);
				g_assert_cmpuint (events->len, >, 0);
			}
			lrg_dynamics_world_step (s.dynamics, (gfloat) STEP, NULL, NULL);
			lrg_destruction_world_step (s.world, STEP);
		}
		g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.wall)), !=, LRG_DESTRUCTIBLE_STATE_INTACT);
		sums[run] = lrg_destruction_world_checksum (s.world);
		scene_clear (&s);
	}
	g_assert_cmpuint (sums[0], ==, sums[1]);
}

/* ==========================================================================
 * Templates
 * ========================================================================== */

/* The properties of one template: defaults, round trips, bad values. */
static void
check_properties (GObject             *template,
                  LrgDestructionWorld *world)
{
	g_autoptr(LrgWeaponDamage)     rifle = lrg_weapon_damage_new_preset ("rifle", NULL);
	g_autoptr(LrgWeaponDamage)     rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage)     bad = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage)     got = NULL;
	g_autoptr(LrgDestructionWorld) got_world = NULL;
	gboolean                       step = FALSE;

	/* defaults: no world, the rifle, stepping on */
	g_object_get (template, "destruction-world", &got_world, "weapon-damage", &got, "step-destruction", &step, NULL);
	g_assert_null (got_world);
	g_assert_nonnull (got);
	g_assert_true (lrg_weapon_damage_equal (got, rifle));
	g_assert_true (step);
	g_clear_pointer (&got, lrg_weapon_damage_free);

	g_object_set (template, "weapon-damage", rocket, "destruction-world", world, "step-destruction", FALSE, NULL);
	g_object_get (template, "destruction-world", &got_world, "weapon-damage", &got, "step-destruction", &step, NULL);
	g_assert_true (got_world == world);
	g_assert_true (lrg_weapon_damage_equal (got, rocket));
	g_assert_false (step);
	g_clear_pointer (&got, lrg_weapon_damage_free);
	g_clear_object (&got_world);

	/* an invalid weapon and NULL keep the current one */
	bad->pellets = 0;
	g_object_set (template, "weapon-damage", bad, NULL);
	g_object_set (template, "weapon-damage", NULL, NULL);
	g_object_get (template, "weapon-damage", &got, NULL);
	g_assert_true (lrg_weapon_damage_equal (got, rocket));

	g_object_set (template, "destruction-world", NULL, "step-destruction", TRUE, NULL);
	g_object_get (template, "destruction-world", &got_world, NULL);
	g_assert_null (got_world);
}

/* The FPS template: without a world firing is what it always was; with
 * one every primary shot queues the weapon's events and the fixed
 * update applies them to the wall in front. */
static void
test_fps (void)
{
	g_autoptr(LrgFPSTemplate)  plain = lrg_fps_template_new ();
	g_autoptr(LrgFPSTemplate)  armed = lrg_fps_template_new ();
	g_autoptr(LrgWeaponDamage) rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(LrgWeaponDamage) shotgun = lrg_weapon_damage_new_preset ("shotgun", NULL);
	g_autoptr(GPtrArray)       plain_hits = event_list ();
	g_autoptr(GPtrArray)       hits = event_list ();
	LrgFPSTemplateClass       *klass = LRG_FPS_TEMPLATE_GET_CLASS (armed);
	LrgGameTemplateClass      *game = LRG_GAME_TEMPLATE_GET_CLASS (armed);
	const LrgDamageEvent      *ev;
	guint                      plain_fired = 0;
	guint                      fired = 0;
	guint                      i;
	Scene                      s;

	scene_init (&s, TRUE, 5.0f);
	check_properties (G_OBJECT (armed), s.world);

	g_signal_connect (plain, "environment-hit", G_CALLBACK (collect_event), plain_hits);
	g_signal_connect_swapped (plain, "fired", G_CALLBACK (count_signal), &plain_fired);
	g_signal_connect (armed, "environment-hit", G_CALLBACK (collect_event), hits);
	g_signal_connect_swapped (armed, "fired", G_CALLBACK (count_signal), &fired);

	/* no world: fired, ammunition used, nothing else */
	g_assert_true (klass->on_fire (plain, TRUE));
	g_assert_cmpuint (plain_fired, ==, 1);
	g_assert_cmpint (lrg_fps_template_get_ammo (plain), ==, 29);
	g_assert_cmpuint (plain_hits->len, ==, 0);
	g_assert_cmpuint (lrg_fps_template_shoot_environment (plain), ==, 0);
	game->fixed_update (LRG_GAME_TEMPLATE (plain), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 0);

	/* a world and a rocket: the same shot also queues one explosion on
	 * the wall's face, 4.85 m down the aim line from the eye (1.7 m) */
	g_object_set (armed, "destruction-world", s.world, "weapon-damage", rocket, NULL);
	g_assert_true (klass->on_fire (armed, TRUE));
	g_assert_cmpuint (fired, ==, 1);
	g_assert_cmpint (lrg_fps_template_get_ammo (armed), ==, 29);
	g_assert_cmpuint (hits->len, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	ev = g_ptr_array_index (hits, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpfloat_with_epsilon (ev->position[0], 0.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->position[1], 1.7, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->position[2], 4.85, 0.01);
	g_assert_cmpfloat (ev->energy, ==, rocket->energy);
	/* the secondary fire does not shoot the environment */
	g_assert_true (klass->on_fire (armed, FALSE));
	g_assert_cmpuint (hits->len, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);

	/* step-destruction off: the fixed update leaves the world alone */
	g_object_set (armed, "step-destruction", FALSE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.wall)), ==, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* on: one step applies the rocket to the wall */
	g_object_set (armed, "step-destruction", TRUE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 0);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.wall)), !=, LRG_DESTRUCTIBLE_STATE_INTACT);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (s.wall, LRG_DESTRUCTION_CHUNK_ATTACHED), <,
	                  lrg_destructible_mesh_get_chunk_count (s.wall));

	/* aiming up 30 degrees and a quarter turn to +x: the aim line
	 * follows the camera (and now misses the wall: the rocket goes off
	 * at the end of its range) */
	lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (armed), 90.0f);
	lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (armed), 30.0f);
	g_assert_cmpuint (lrg_fps_template_shoot_environment (armed), ==, 1);
	g_assert_cmpuint (hits->len, ==, 2);
	ev = g_ptr_array_index (hits, 1);
	g_assert_cmpfloat_with_epsilon (ev->direction[0], cos (G_PI / 6.0), 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[1], 0.5, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[2], 0.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->position[0], rocket->range * cos (G_PI / 6.0), 1e-3);

	/* a shotgun: nine events a shot, each shot with another seed */
	lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (armed), 0.0f);
	lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (armed), 0.0f);
	g_object_set (armed, "weapon-damage", shotgun, NULL);
	g_assert_cmpuint (lrg_fps_template_shoot_environment (armed), ==, 9);
	g_assert_cmpuint (lrg_fps_template_shoot_environment (armed), ==, 9);
	g_assert_cmpuint (hits->len, ==, 20);
	for (i = 0; i < 9; i++)
	{
		const LrgDamageEvent *first = g_ptr_array_index (hits, 2 + i);
		const LrgDamageEvent *second = g_ptr_array_index (hits, 11 + i);

		g_assert_true (memcmp (first->direction, second->direction, sizeof first->direction) != 0);
	}

	/* out of ammunition nothing is fired at all */
	lrg_fps_template_set_ammo (armed, 0);
	g_assert_false (klass->on_fire (armed, TRUE));
	g_assert_cmpuint (hits->len, ==, 20);

	g_object_set (armed, "destruction-world", NULL, NULL);
	scene_clear (&s);
}

/* The third-person template: attacks do nothing by default; with a
 * world they fire along the way the character faces, the camera's look
 * direction when aiming, or at the lock-on target. */
static void
test_third_person (void)
{
	g_autoptr(LrgThirdPersonTemplate) plain = lrg_third_person_template_new ();
	g_autoptr(LrgThirdPersonTemplate) armed = lrg_third_person_template_new ();
	g_autoptr(LrgWeaponDamage)        rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(GPtrArray)              hits = event_list ();
	LrgThirdPersonTemplateClass      *klass = LRG_THIRD_PERSON_TEMPLATE_GET_CLASS (armed);
	LrgGameTemplateClass             *game = LRG_GAME_TEMPLATE_GET_CLASS (armed);
	const LrgDamageEvent             *ev;
	gdouble                           len;
	Scene                             s;

	scene_init (&s, FALSE, 5.0f);
	check_properties (G_OBJECT (armed), s.world);
	g_signal_connect (armed, "environment-hit", G_CALLBACK (collect_event), hits);

	/* no world: the default attack still reports "no attack system" */
	g_assert_false (klass->on_attack (plain, 0));
	g_assert_cmpuint (lrg_third_person_template_shoot_environment (plain), ==, 0);
	game->fixed_update (LRG_GAME_TEMPLATE (plain), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 0);

	/* a world: the attack fires from 1.3 m up, level, the way the
	 * character faces (+z), onto the wall */
	g_object_set (armed, "destruction-world", s.world, "weapon-damage", rocket, NULL);
	g_assert_true (klass->on_attack (armed, 0));
	g_assert_cmpuint (hits->len, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	ev = g_ptr_array_index (hits, 0);
	g_assert_cmpfloat_with_epsilon (ev->position[1], 1.3, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->position[2], 4.85, 0.01);

	/* step-destruction off, then on */
	g_object_set (armed, "step-destruction", FALSE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (s.world), ==, 1);
	g_object_set (armed, "step-destruction", TRUE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (s.world), ==, 1);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (s.wall)), !=, LRG_DESTRUCTIBLE_STATE_INTACT);

	/* aiming: the orbit camera's look direction (a positive pitch looks
	 * down) */
	lrg_third_person_template_set_aim_mode (armed, LRG_THIRD_PERSON_AIM_MODE_AIM);
	lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (armed), 90.0f);
	lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (armed), 30.0f);
	g_assert_cmpuint (lrg_third_person_template_shoot_environment (armed), ==, 1);
	ev = g_ptr_array_index (hits, 1);
	g_assert_cmpfloat_with_epsilon (ev->direction[0], cos (G_PI / 6.0), 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[1], -0.5, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[2], 0.0, 1e-6);

	/* locked on: at the target */
	lrg_third_person_template_set_lock_on_target (armed, 3.0f, 1.3f, 4.0f);
	g_assert_true (klass->on_attack (armed, 1));
	ev = g_ptr_array_index (hits, 2);
	len = sqrt (3.0 * 3.0 + 4.0 * 4.0);
	g_assert_cmpfloat_with_epsilon (ev->direction[0], 3.0 / len, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[1], 0.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (ev->direction[2], 4.0 / len, 1e-6);

	g_object_set (armed, "destruction-world", NULL, NULL);
	scene_clear (&s);
}

/* A side-view fort of 32-unit tiles that are a metre, as a destructible
 * tilemap in @world. */
static LrgDestructibleTilemap *
tile_fort (LrgDestructionWorld *world)
{
	static const gchar *plan =
		"......\n"
		".####.\n"
		"......\n"
		"......\n"
		"......\n"
		"######\n";
	g_autoptr(LrgProcgenGrid)         grid = lrg_procgen_grid_new_from_string (plan, NULL);
	g_autoptr(LrgProcgenTileRules)    rules = lrg_procgen_tile_rules_new ();
	g_autoptr(LrgTileset)             tileset = lrg_tileset_new_empty (32, 32, 4, 4);
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(GError)                 error = NULL;
	LrgDestructibleTilemap           *fort;

	g_assert_nonnull (grid);
	lrg_procgen_tile_rules_set_rule (rules, LRG_PROCGEN_CELL_FLOOR, 0, LRG_PROCGEN_AUTOTILE_NONE);
	lrg_procgen_tile_rules_set_rule (rules, LRG_PROCGEN_CELL_WALL, 1, LRG_PROCGEN_AUTOTILE_NONE);
	fort = lrg_procgen_structure_build_tilemap (grid, "fort", rules, tileset, brick, 32.0, &error);
	g_assert_no_error (error);
	g_assert_nonnull (fort);
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (fort), NULL));
	return fort;
}

/* The 2D shooter: the player's projectiles also fire the weapon in the
 * XY plane, scaled by units-per-meter. */
static void
test_shooter_2d (void)
{
	g_autoptr(LrgShooter2DTemplate)   plain = lrg_shooter_2d_template_new ();
	g_autoptr(LrgShooter2DTemplate)   armed = lrg_shooter_2d_template_new ();
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	g_autoptr(LrgDestructibleTilemap) fort = tile_fort (world);
	g_autoptr(LrgWeaponDamage)        rocket = lrg_weapon_damage_new_preset ("rocket", NULL);
	g_autoptr(GPtrArray)              hits = event_list ();
	LrgShooter2DTemplateClass        *klass = LRG_SHOOTER_2D_TEMPLATE_GET_CLASS (armed);
	LrgGameTemplateClass             *game = LRG_GAME_TEMPLATE_GET_CLASS (armed);
	const LrgDamageEvent             *ev;
	const gdouble                     from[3] = { 80.0, 140.0, 0.0 };
	const gdouble                     up[3] = { 0.0, -1.0, 0.0 };
	const gdouble                     left[3] = { -1.0, 0.0, 0.0 };
	gdouble                           d = 0.0;
	gdouble                           upm = 0.0;
	gdouble                           before;

	/* the tiles themselves are traced: the row over the player, not the
	 * map's bounds the player stands inside of */
	g_assert_true (lrg_weapon_damage_trace (world, from, up, 1000.0, &d));
	g_assert_cmpfloat (d, >=, 140.0 - 64.0);
	g_assert_cmpfloat (d, <=, 140.0 - 64.0 + 8.0);
	g_assert_false (lrg_weapon_damage_trace (world, from, left, 1000.0, &d));

	check_properties (G_OBJECT (armed), world);
	g_object_get (armed, "units-per-meter", &upm, NULL);
	g_assert_cmpfloat (upm, ==, 1.0);
	g_signal_connect (armed, "environment-hit", G_CALLBACK (collect_event), hits);

	/* no world: a projectile, nothing else */
	g_object_set (plain, "player-x", 80.0f, "player-y", 140.0f, NULL);
	g_assert_true (lrg_shooter_2d_template_fire (plain));
	g_assert_cmpuint (lrg_shooter_2d_template_get_active_projectile_count (plain), ==, 1);
	g_assert_cmpuint (lrg_shooter_2d_template_shoot_environment (plain, 80.0f, 140.0f, 0.0f, -1.0f), ==, 0);
	game->fixed_update (LRG_GAME_TEMPLATE (plain), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (world), ==, 0);
	g_assert_cmpuint (lrg_destruction_world_get_tick (world), ==, 0);

	/* a world, 32 units a metre: the shot (up, from under the wall row)
	 * also queues a blast on the row's underside, its radius in units */
	g_object_set (armed, "destruction-world", world, "weapon-damage", rocket, "units-per-meter", 32.0,
	              "player-x", 80.0f, "player-y", 140.0f, NULL);
	g_object_get (armed, "units-per-meter", &upm, NULL);
	g_assert_cmpfloat (upm, ==, 32.0);
	g_assert_true (lrg_shooter_2d_template_fire (armed));
	g_assert_cmpuint (lrg_shooter_2d_template_get_active_projectile_count (armed), ==, 1);
	g_assert_cmpuint (hits->len, ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (world), ==, 1);
	ev = g_ptr_array_index (hits, 0);
	g_assert_cmpint (ev->kind, ==, LRG_DAMAGE_KIND_EXPLOSION);
	g_assert_cmpfloat_with_epsilon (ev->position[0], 80.0, 1e-6);
	g_assert_cmpfloat (ev->position[1], <=, 64.0);
	g_assert_cmpfloat (ev->position[1], >=, 56.0);
	g_assert_cmpfloat (ev->position[2], ==, 0.0);
	g_assert_cmpfloat (ev->radius, ==, rocket->radius * 32.0);
	g_assert_cmpfloat (ev->energy, ==, rocket->energy);
	/* an enemy's projectile (owner 1) is not the player's weapon */
	g_assert_true (klass->spawn_projectile (armed, 80.0f, 140.0f, 0.0f, -1.0f, 100.0f, 1));
	g_assert_cmpuint (hits->len, ==, 1);

	/* step-destruction off, then on: the tile over the player takes it */
	before = lrg_destructible_tilemap_get_health (fort, 2, 1);
	g_assert_cmpfloat (before, >, 0.0);
	g_object_set (armed, "step-destruction", FALSE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (world), ==, 0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (fort, 2, 1), ==, before);
	g_object_set (armed, "step-destruction", TRUE, NULL);
	game->fixed_update (LRG_GAME_TEMPLATE (armed), STEP);
	g_assert_cmpuint (lrg_destruction_world_get_tick (world), ==, 1);
	g_assert_cmpuint (lrg_destruction_world_get_pending_count (world), ==, 0);
	g_assert_cmpfloat (lrg_destructible_tilemap_get_health (fort, 2, 1), <, before);
	g_assert_cmpint (lrg_destructible_get_state (LRG_DESTRUCTIBLE (fort)), !=, LRG_DESTRUCTIBLE_STATE_INTACT);

	g_object_set (armed, "destruction-world", NULL, NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/weapon-damage/presets", test_presets);
	g_test_add_func ("/weapon-damage/validate", test_validate);
	g_test_add_func ("/weapon-damage/pellets", test_pellets);
	g_test_add_func ("/weapon-damage/make-events", test_make_events);
	g_test_add_func ("/weapon-damage/trace", test_trace);
	g_test_add_func ("/weapon-damage/fire", test_fire);
	g_test_add_func ("/weapon-damage/fire-deterministic", test_fire_deterministic);
	g_test_add_func ("/weapon-damage/template/fps", test_fps);
	g_test_add_func ("/weapon-damage/template/third-person", test_third_person);
	g_test_add_func ("/weapon-damage/template/shooter-2d", test_shooter_2d);

	return g_test_run ();
}
