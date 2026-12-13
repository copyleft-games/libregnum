/* test-damage-event.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDamageEvent and LrgDamageResult: the constructors' physics
 * (energy and impulse formulas), argument checks, validation of every
 * field, the falloff curves against their formulas, distances for every
 * kind, energy and impulse at points, bounds, derived seeds, the
 * 128-byte record (layout, round trip, every corruption) and bit-flip
 * fuzz, and the result helpers.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

static const gdouble origin[3] = { 0.0, 0.0, 0.0 };
static const gdouble down[3] = { 0.0, -1.0, 0.0 };
static const gdouble east[3] = { 1.0, 0.0, 0.0 };

/* ==========================================================================
 * Constructors
 * ========================================================================== */

static void
test_new_defaults (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new (LRG_DAMAGE_KIND_CRUSH, LRG_DAMAGE_TYPE_CRUSH);

	g_assert_cmpint (e->kind, ==, LRG_DAMAGE_KIND_CRUSH);
	g_assert_cmpint (e->type, ==, LRG_DAMAGE_TYPE_CRUSH);
	g_assert_cmpint (e->falloff, ==, LRG_DAMAGE_FALLOFF_LINEAR);
	g_assert_cmpfloat (e->direction[1], ==, -1.0);
	g_assert_cmpfloat (e->radius, ==, 1.0);
	g_assert_cmpfloat (e->energy, ==, 0.0);
	g_assert_true (lrg_damage_event_validate (e, NULL));
}

static void
test_impact (void)
{
	const gdouble dir[3] = { 0.0, 0.0, -2.0 };
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_impact (origin, dir, 40.0, 10.0, 0.5);

	/* E = p v / 2, direction normalised, blunt, quadratic */
	g_assert_nonnull (e);
	g_assert_cmpfloat (e->energy, ==, 200.0);
	g_assert_cmpfloat (e->impulse, ==, 40.0);
	g_assert_cmpfloat (e->direction[2], ==, -1.0);
	g_assert_cmpint (e->type, ==, LRG_DAMAGE_TYPE_BLUNT);
	g_assert_cmpint (e->falloff, ==, LRG_DAMAGE_FALLOFF_QUADRATIC);
	g_assert_true (lrg_damage_event_validate (e, NULL));

	/* invalid arguments */
	g_assert_null (lrg_damage_event_new_impact (origin, origin, 1.0, 1.0, 1.0));
	g_assert_null (lrg_damage_event_new_impact (origin, down, 0.0, 1.0, 1.0));
	g_assert_null (lrg_damage_event_new_impact (origin, down, 1.0, -1.0, 1.0));
	g_assert_null (lrg_damage_event_new_impact (origin, down, 1.0, 1.0, 0.0));
	g_assert_null (lrg_damage_event_new_impact (origin, down, NAN, 1.0, 1.0));
	{
		const gdouble bad[3] = { INFINITY, 0.0, 0.0 };

		g_assert_null (lrg_damage_event_new_impact (bad, down, 1.0, 1.0, 1.0));
	}
}

static void
test_explosion (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (origin, 5.0, 8.0e5);

	/* p = sqrt (2 E x 1 kg) */
	g_assert_nonnull (e);
	g_assert_cmpfloat_with_epsilon (e->impulse, sqrt (1.6e6), 1e-9);
	g_assert_cmpint (e->type, ==, LRG_DAMAGE_TYPE_BLAST);
	g_assert_cmpint (e->falloff, ==, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE);
	g_assert_cmpfloat (e->direction[0], ==, 0.0);
	g_assert_cmpfloat (e->direction[1], ==, 0.0);
	g_assert_true (lrg_damage_event_validate (e, NULL));
	g_assert_null (lrg_damage_event_new_explosion (origin, 0.0, 1.0));
	g_assert_null (lrg_damage_event_new_explosion (origin, 1.0, 0.0));
}

static void
test_projectile (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_projectile (origin, east, 0.01, 800.0, 0.005, 300.0);

	/* E = m v^2 / 2 = 3200 J; p = m v = 8 N s */
	g_assert_nonnull (e);
	g_assert_cmpfloat_with_epsilon (e->energy, 3200.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (e->impulse, 8.0, 1e-12);
	g_assert_cmpfloat (e->length, ==, 300.0);
	g_assert_cmpint (e->type, ==, LRG_DAMAGE_TYPE_PIERCE);
	g_assert_true (lrg_damage_event_validate (e, NULL));
	g_assert_null (lrg_damage_event_new_projectile (origin, east, 0.0, 1.0, 1.0, 1.0));
	g_assert_null (lrg_damage_event_new_projectile (origin, east, 1.0, 1.0, 1.0, 0.0));
}

static void
test_crush_and_slice (void)
{
	g_autoptr(LrgDamageEvent) c = lrg_damage_event_new_crush (origin, down, 9810.0, 1.0);
	g_autoptr(LrgDamageEvent) s = lrg_damage_event_new_slice (origin, east, 2.0, 500.0);

	g_assert_nonnull (c);
	g_assert_cmpfloat (c->force, ==, 9810.0);
	g_assert_cmpfloat (c->energy, ==, 0.0);
	g_assert_cmpint (c->type, ==, LRG_DAMAGE_TYPE_CRUSH);
	g_assert_true (lrg_damage_event_validate (c, NULL));
	g_assert_nonnull (s);
	g_assert_cmpint (s->type, ==, LRG_DAMAGE_TYPE_CUT);
	g_assert_cmpfloat (s->energy, ==, 500.0);
	g_assert_true (lrg_damage_event_validate (s, NULL));
	g_assert_null (lrg_damage_event_new_crush (origin, down, 0.0, 1.0));
	g_assert_null (lrg_damage_event_new_slice (origin, origin, 1.0, 1.0));
}

/* ==========================================================================
 * Validation: every field, one at a time
 * ========================================================================== */

/* expect_invalid:
 * @e fails validation with INVALID_ARGUMENT naming @field. */
static void
expect_invalid (const LrgDamageEvent *e,
                const gchar          *field)
{
	g_autoptr(GError) error = NULL;

	g_assert_false (lrg_damage_event_validate (e, &error));
	g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
	g_assert_nonnull (strstr (error->message, field));
}

static void
test_validate (void)
{
	g_autoptr(LrgDamageEvent) good = lrg_damage_event_new_impact (origin, down, 10.0, 5.0, 1.0);
	LrgDamageEvent e;

	e = *good; e.kind = (LrgDamageKind) 9;          expect_invalid (&e, "kind");
	e = *good; e.type = (LrgDamageType) 9;          expect_invalid (&e, "type");
	e = *good; e.falloff = (LrgDamageFalloff) 9;    expect_invalid (&e, "falloff");
	e = *good; e.position[1] = NAN;                 expect_invalid (&e, "position");
	e = *good; e.direction[0] = INFINITY;           expect_invalid (&e, "direction");
	e = *good; e.direction[1] = -0.5;               expect_invalid (&e, "direction");
	e = *good; e.direction[1] = 0.0;                expect_invalid (&e, "direction");
	e = *good; e.radius = 0.0;                      expect_invalid (&e, "radius");
	e = *good; e.radius = NAN;                      expect_invalid (&e, "radius");
	e = *good; e.length = 1.0;                      expect_invalid (&e, "length");
	e = *good; e.kind = LRG_DAMAGE_KIND_PROJECTILE; expect_invalid (&e, "length");
	e = *good; e.energy = -1.0;                     expect_invalid (&e, "energy");
	e = *good; e.impulse = NAN;                     expect_invalid (&e, "impulse");
	e = *good; e.force = -2.0;                      expect_invalid (&e, "force");

	/* an explosion may have no direction; other kinds may not */
	e = *good; e.kind = LRG_DAMAGE_KIND_EXPLOSION; e.direction[1] = 0.0;
	g_assert_true (lrg_damage_event_validate (&e, NULL));
}

/* ==========================================================================
 * Falloff and geometry
 * ========================================================================== */

static void
test_falloff_curves (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new (LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_BLUNT);
	gdouble d;

	e->radius = 4.0;
	/* the documented formulas at every quarter of the radius */
	for (d = 0.0; d < 4.0; d += 0.25)
	{
		gdouble t = d / 4.0;

		e->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
		g_assert_cmpfloat (lrg_damage_event_falloff_at (e, d), ==, 1.0);
		e->falloff = LRG_DAMAGE_FALLOFF_LINEAR;
		g_assert_cmpfloat_with_epsilon (lrg_damage_event_falloff_at (e, d), 1.0 - t, 1e-12);
		e->falloff = LRG_DAMAGE_FALLOFF_QUADRATIC;
		g_assert_cmpfloat_with_epsilon (lrg_damage_event_falloff_at (e, d), (1.0 - t) * (1.0 - t), 1e-12);
		e->falloff = LRG_DAMAGE_FALLOFF_INVERSE_SQUARE;
		g_assert_cmpfloat_with_epsilon (lrg_damage_event_falloff_at (e, d), 1.0 / (1.0 + 16.0 * t * t), 1e-12);
	}
	/* zero at and past the radius for every curve; negatives clamp to 0 */
	for (e->falloff = LRG_DAMAGE_FALLOFF_CONSTANT; e->falloff <= LRG_DAMAGE_FALLOFF_INVERSE_SQUARE; e->falloff++)
	{
		g_assert_cmpfloat (lrg_damage_event_falloff_at (e, 4.0), ==, 0.0);
		g_assert_cmpfloat (lrg_damage_event_falloff_at (e, 100.0), ==, 0.0);
		g_assert_cmpfloat (lrg_damage_event_falloff_at (e, NAN), ==, 0.0);
		g_assert_cmpfloat (lrg_damage_event_falloff_at (e, -1.0), ==, lrg_damage_event_falloff_at (e, 0.0));
	}
	e->falloff = (LrgDamageFalloff) 42;
	g_assert_cmpfloat (lrg_damage_event_falloff_at (e, 0.0), ==, 0.0);
}

static void
test_distances (void)
{
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (origin, 10.0, 1.0);
	g_autoptr(LrgDamageEvent) shot = lrg_damage_event_new_projectile (origin, east, 1.0, 1.0, 0.1, 10.0);
	g_autoptr(LrgDamageEvent) cut = lrg_damage_event_new_slice (origin, east, 5.0, 1.0);
	const gdouble p345[3] = { 3.0, 4.0, 0.0 };
	const gdouble mid[3] = { 5.0, 2.0, 0.0 };
	const gdouble behind[3] = { -3.0, 4.0, 0.0 };
	const gdouble past[3] = { 13.0, 4.0, 0.0 };
	const gdouble in_plane[3] = { 0.0, 3.0, 4.0 };
	const gdouble off_plane[3] = { 0.1, 0.0, 0.0 };

	/* point kinds: Euclidean */
	g_assert_cmpfloat (lrg_damage_event_distance_to (blast, p345), ==, 5.0);
	/* projectile: distance to the flight segment, clamped at both ends */
	g_assert_cmpfloat (lrg_damage_event_distance_to (shot, mid), ==, 2.0);
	g_assert_cmpfloat (lrg_damage_event_distance_to (shot, behind), ==, 5.0);
	g_assert_cmpfloat (lrg_damage_event_distance_to (shot, past), ==, 5.0);
	/* slice: in-plane radius, or twenty times the plane distance */
	g_assert_cmpfloat (lrg_damage_event_distance_to (cut, in_plane), ==, 5.0);
	g_assert_cmpfloat_with_epsilon (lrg_damage_event_distance_to (cut, off_plane), 2.0, 1e-12);
}

static void
test_energy_and_impulse (void)
{
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (origin, 10.0, 1000.0);
	g_autoptr(LrgDamageEvent) hit = lrg_damage_event_new_impact (origin, down, 10.0, 2.0, 2.0);
	const gdouble p[3] = { 0.0, 5.0, 0.0 };
	const gdouble far[3] = { 0.0, 50.0, 0.0 };
	gdouble imp[3];

	/* energy = E x falloff (inverse square at t = 0.5: 1 / 5) */
	g_assert_cmpfloat_with_epsilon (lrg_damage_event_energy_at (blast, p), 200.0, 1e-9);
	g_assert_cmpfloat (lrg_damage_event_energy_at (blast, far), ==, 0.0);

	/* explosion: radially outward */
	lrg_damage_event_impulse_at (blast, p, imp);
	g_assert_cmpfloat (imp[0], ==, 0.0);
	g_assert_cmpfloat_with_epsilon (imp[1], sqrt (2000.0) / 5.0, 1e-9);
	/* at the very centre: straight up */
	lrg_damage_event_impulse_at (blast, origin, imp);
	g_assert_cmpfloat_with_epsilon (imp[1], sqrt (2000.0), 1e-9);
	/* out of reach: nothing */
	lrg_damage_event_impulse_at (blast, far, imp);
	g_assert_cmpfloat (imp[0] + imp[1] + imp[2], ==, 0.0);
	/* a blow pushes along its direction */
	lrg_damage_event_impulse_at (hit, origin, imp);
	g_assert_cmpfloat (imp[1], ==, -10.0);
}

static void
test_bounds (void)
{
	const gdouble start[3] = { 1.0, 2.0, 3.0 };
	g_autoptr(LrgDamageEvent) blast = lrg_damage_event_new_explosion (start, 2.0, 1.0);
	g_autoptr(LrgDamageEvent) shot = lrg_damage_event_new_projectile (start, down, 1.0, 1.0, 0.5, 10.0);
	gdouble mn[3];
	gdouble mx[3];

	lrg_damage_event_get_bounds (blast, mn, mx);
	g_assert_cmpfloat (mn[0], ==, -1.0);
	g_assert_cmpfloat (mx[2], ==, 5.0);
	/* the swept sphere of the flight */
	lrg_damage_event_get_bounds (shot, mn, mx);
	g_assert_cmpfloat (mn[1], ==, -8.5);
	g_assert_cmpfloat (mx[1], ==, 2.5);
	g_assert_cmpfloat (mn[0], ==, 0.5);
	g_assert_cmpfloat (mx[0], ==, 1.5);
}

static void
test_derive_seed (void)
{
	g_autoptr(LrgDamageEvent) a = lrg_damage_event_new_explosion (origin, 2.0, 1.0);
	g_autoptr(LrgDamageEvent) b = lrg_damage_event_copy (a);
	GHashTable *seen = g_hash_table_new (g_int64_hash, g_int64_equal);
	guint64    *keys = g_new (guint64, 256);
	guint       i;

	/* deterministic, sensitive to the salt, the seed and the position */
	g_assert_cmpuint (lrg_damage_event_derive_seed (a, 1), ==, lrg_damage_event_derive_seed (b, 1));
	g_assert_cmpuint (lrg_damage_event_derive_seed (a, 1), !=, lrg_damage_event_derive_seed (a, 2));
	b->seed = 99;
	g_assert_cmpuint (lrg_damage_event_derive_seed (a, 1), !=, lrg_damage_event_derive_seed (b, 1));
	b->seed = a->seed;
	b->position[0] = 1e-9;
	g_assert_cmpuint (lrg_damage_event_derive_seed (a, 1), !=, lrg_damage_event_derive_seed (b, 1));
	/* the tick does not matter (a replayed event keeps its seed) */
	b->position[0] = 0.0;
	b->tick = 5;
	g_assert_cmpuint (lrg_damage_event_derive_seed (a, 1), ==, lrg_damage_event_derive_seed (b, 1));

	/* 256 salts give 256 distinct seeds */
	for (i = 0; i < 256; i++)
	{
		keys[i] = lrg_damage_event_derive_seed (a, i);
		g_hash_table_add (seen, &keys[i]);
	}
	g_assert_cmpuint (g_hash_table_size (seen), ==, 256);
	g_hash_table_unref (seen);
	g_free (keys);
}

/* ==========================================================================
 * Wire record
 * ========================================================================== */

static void
test_bytes_round_trip (void)
{
	const gdouble pos[3] = { -12.5, 1e-300, 3.0e8 };
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_projectile (pos, east, 2.0, 300.0, 0.05, 1500.0);
	g_autoptr(GBytes) b = NULL;
	g_autoptr(LrgDamageEvent) back = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *d;

	e->instigator = G_GUINT64_CONSTANT (0xdeadbeefcafef00d);
	e->seed = 42;
	e->tick = 123456789;
	b = lrg_damage_event_to_bytes (e);
	g_assert_cmpuint (g_bytes_get_size (b), ==, LRG_DAMAGE_EVENT_BYTES);
	/* the documented header */
	d = g_bytes_get_data (b, NULL);
	g_assert_cmpmem (d, 4, "LRDE", 4);
	g_assert_cmpuint (d[4], ==, LRG_DESTRUCTION_FORMAT_VERSION);
	g_assert_cmpuint (d[5], ==, LRG_DAMAGE_KIND_PROJECTILE);
	g_assert_cmpuint (d[6], ==, LRG_DAMAGE_TYPE_PIERCE);
	g_assert_cmpuint (d[7], ==, LRG_DAMAGE_FALLOFF_CONSTANT);
	/* the tick sits little-endian at byte 112 */
	g_assert_cmpuint (d[112], ==, 123456789 & 0xff);

	back = lrg_damage_event_new_from_bytes (b, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_damage_event_equal (e, back));
	back->tick++;
	g_assert_false (lrg_damage_event_equal (e, back));
}

/* reencode:
 * Rewrites @d's checksum so only the field change is tested. */
static GBytes *
with_checksum (guint8 *d)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	guint   i;

	for (i = 0; i < 120; i++)
	{
		h ^= d[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	for (i = 0; i < 8; i++)
		d[120 + i] = (guint8) (h >> (8 * i));
	return g_bytes_new (d, LRG_DAMAGE_EVENT_BYTES);
}

static void
test_bytes_corruption (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (origin, 3.0, 10.0);
	g_autoptr(GBytes) b = lrg_damage_event_to_bytes (e);
	g_autoptr(GError) error = NULL;
	guint8 d[LRG_DAMAGE_EVENT_BYTES];

	/* wrong size */
	{
		g_autoptr(GBytes) short_b = g_bytes_new (g_bytes_get_data (b, NULL), 100);

		g_assert_null (lrg_damage_event_new_from_bytes (short_b, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* bad magic (with a valid checksum) */
	memcpy (d, g_bytes_get_data (b, NULL), sizeof (d));
	d[0] = 'X';
	{
		g_autoptr(GBytes) bb = with_checksum (d);

		g_assert_null (lrg_damage_event_new_from_bytes (bb, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* bad checksum */
	memcpy (d, g_bytes_get_data (b, NULL), sizeof (d));
	d[60] ^= 1;
	{
		g_autoptr(GBytes) bb = g_bytes_new (d, sizeof (d));

		g_assert_null (lrg_damage_event_new_from_bytes (bb, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* other version */
	memcpy (d, g_bytes_get_data (b, NULL), sizeof (d));
	d[4] = 2;
	{
		g_autoptr(GBytes) bb = with_checksum (d);

		g_assert_null (lrg_damage_event_new_from_bytes (bb, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION);
		g_clear_error (&error);
	}
	/* an out-of-range field behind a valid checksum */
	memcpy (d, g_bytes_get_data (b, NULL), sizeof (d));
	d[5] = 200;
	{
		g_autoptr(GBytes) bb = with_checksum (d);

		g_assert_null (lrg_damage_event_new_from_bytes (bb, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT);
		g_clear_error (&error);
	}
}

static void
test_bytes_bitflip_fuzz (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_slice (east, down, 4.0, 77.0);
	g_autoptr(GBytes) b = lrg_damage_event_to_bytes (e);
	guint bit;

	/* every single-bit flip is caught (FNV-1a over the record) */
	for (bit = 0; bit < LRG_DAMAGE_EVENT_BYTES * 8; bit++)
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) bb = NULL;
		g_autoptr(LrgDamageEvent) r = NULL;
		guint8 d[LRG_DAMAGE_EVENT_BYTES];

		memcpy (d, g_bytes_get_data (b, NULL), sizeof (d));
		d[bit / 8] ^= (guint8) (1u << (bit % 8));
		bb = g_bytes_new (d, sizeof (d));
		r = lrg_damage_event_new_from_bytes (bb, &error);
		g_assert_null (r);
		g_assert_true (error != NULL && error->domain == LRG_DESTRUCTION_ERROR);
	}
}

/* ==========================================================================
 * Boxed types and results
 * ========================================================================== */

static void
test_boxed (void)
{
	g_autoptr(LrgDamageEvent) e = lrg_damage_event_new_explosion (origin, 1.0, 1.0);
	LrgDamageEvent *copy = g_boxed_copy (LRG_TYPE_DAMAGE_EVENT, e);
	LrgDamageResult r;
	LrgDamageResult *rc;

	g_assert_true (lrg_damage_event_equal (e, copy));
	g_boxed_free (LRG_TYPE_DAMAGE_EVENT, copy);
	lrg_damage_event_free (NULL);

	lrg_damage_result_init (&r, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpint (r.state_before, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_cmpint (r.state_after, ==, LRG_DESTRUCTIBLE_STATE_DAMAGED);
	g_assert_false (lrg_damage_result_changed (&r));
	r.pieces_damaged = 1;
	g_assert_true (lrg_damage_result_changed (&r));
	lrg_damage_result_init (&r, LRG_DESTRUCTIBLE_STATE_INTACT);
	r.state_after = LRG_DESTRUCTIBLE_STATE_BROKEN;
	g_assert_true (lrg_damage_result_changed (&r));
	lrg_damage_result_init (&r, LRG_DESTRUCTIBLE_STATE_INTACT);
	r.volume_removed = 0.5;
	rc = lrg_damage_result_copy (&r);
	g_assert_true (lrg_damage_result_changed (rc));
	g_assert_cmpfloat (rc->volume_removed, ==, 0.5);
	lrg_damage_result_free (rc);
	rc = g_boxed_copy (LRG_TYPE_DAMAGE_RESULT, &r);
	g_boxed_free (LRG_TYPE_DAMAGE_RESULT, rc);
	lrg_damage_result_free (NULL);
}

static void
test_enum_types (void)
{
	/* every enum of the module is registered with the documented nicks */
	g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_DAMAGE_KIND);
	g_autoptr(GEnumClass) types = g_type_class_ref (LRG_TYPE_DAMAGE_TYPE);
	g_autoptr(GEnumClass) falloff = g_type_class_ref (LRG_TYPE_DAMAGE_FALLOFF);
	g_autoptr(GEnumClass) dims = g_type_class_ref (LRG_TYPE_DESTRUCTION_DIMENSION);
	g_autoptr(GEnumClass) states = g_type_class_ref (LRG_TYPE_DESTRUCTIBLE_STATE);
	g_autoptr(GEnumClass) effects = g_type_class_ref (LRG_TYPE_DESTRUCTION_EFFECT_KIND);
	g_autoptr(GEnumClass) sounds = g_type_class_ref (LRG_TYPE_DESTRUCTION_SOUND);
	g_autoptr(GEnumClass) errors = g_type_class_ref (LRG_TYPE_DESTRUCTION_ERROR);
	g_autoptr(GEnumClass) patterns = g_type_class_ref (LRG_TYPE_FRACTURE_PATTERN);

	g_assert_cmpuint (kinds->n_values, ==, 5);
	g_assert_cmpuint (types->n_values, ==, LRG_DAMAGE_TYPE_COUNT);
	g_assert_cmpuint (falloff->n_values, ==, 4);
	g_assert_cmpuint (dims->n_values, ==, 2);
	g_assert_cmpuint (states->n_values, ==, 4);
	g_assert_cmpuint (effects->n_values, ==, 6);
	g_assert_cmpuint (sounds->n_values, ==, 6);
	g_assert_cmpuint (errors->n_values, ==, 8);
	g_assert_cmpuint (patterns->n_values, ==, 5);
	g_assert_cmpstr (g_enum_get_value (falloff, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE)->value_nick, ==, "inverse-square");
	g_assert_cmpstr (g_enum_get_value (patterns, LRG_FRACTURE_PATTERN_SPLINTER)->value_nick, ==, "splinter");
	g_assert_cmpuint (lrg_destruction_error_quark (), ==, LRG_DESTRUCTION_ERROR);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/destruction/event/new-defaults", test_new_defaults);
	g_test_add_func ("/destruction/event/impact", test_impact);
	g_test_add_func ("/destruction/event/explosion", test_explosion);
	g_test_add_func ("/destruction/event/projectile", test_projectile);
	g_test_add_func ("/destruction/event/crush-and-slice", test_crush_and_slice);
	g_test_add_func ("/destruction/event/validate", test_validate);
	g_test_add_func ("/destruction/event/falloff-curves", test_falloff_curves);
	g_test_add_func ("/destruction/event/distances", test_distances);
	g_test_add_func ("/destruction/event/energy-and-impulse", test_energy_and_impulse);
	g_test_add_func ("/destruction/event/bounds", test_bounds);
	g_test_add_func ("/destruction/event/derive-seed", test_derive_seed);
	g_test_add_func ("/destruction/event/bytes-round-trip", test_bytes_round_trip);
	g_test_add_func ("/destruction/event/bytes-corruption", test_bytes_corruption);
	g_test_add_func ("/destruction/event/bytes-bitflip-fuzz", test_bytes_bitflip_fuzz);
	g_test_add_func ("/destruction/event/boxed", test_boxed);
	g_test_add_func ("/destruction/event/enum-types", test_enum_types);

	return g_test_run ();
}
