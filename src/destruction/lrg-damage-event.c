/* lrg-damage-event.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDamageEvent and LrgDamageResult: constructors, falloff geometry and
 * the fixed 128-byte wire record.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-damage-event.h"
#include "lrg-destruction-private.h"

G_DEFINE_BOXED_TYPE (LrgDamageEvent, lrg_damage_event, lrg_damage_event_copy, lrg_damage_event_free)
G_DEFINE_BOXED_TYPE (LrgDamageResult, lrg_damage_result, lrg_damage_result_copy, lrg_damage_result_free)

/* byte offsets of the wire record */
#define OFF_MAGIC      (0)
#define OFF_VERSION    (4)
#define OFF_KIND       (5)
#define OFF_TYPE       (6)
#define OFF_FALLOFF    (7)
#define OFF_POSITION   (8)
#define OFF_DIRECTION  (32)
#define OFF_RADIUS     (56)
#define OFF_LENGTH     (64)
#define OFF_ENERGY     (72)
#define OFF_IMPULSE    (80)
#define OFF_FORCE      (88)
#define OFF_INSTIGATOR (96)
#define OFF_SEED       (104)
#define OFF_TICK       (112)
#define OFF_CHECKSUM   (120)

/* a slice reaches points this many times closer to its plane than to
 * the rim of its disc (keeps the cut thin) */
#define SLICE_THINNESS (20.0)

/* ==========================================================================
 * Small vector helpers
 * ========================================================================== */

static gdouble
dot3 (const gdouble *a,
      const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gdouble
len3 (const gdouble *a)
{
	return sqrt (dot3 (a, a));
}

/* normalize_into:
 * Writes @v / |v| into @out; FALSE (out untouched) for a zero or
 * non-finite vector. */
static gboolean
normalize_into (const gdouble *v,
                gdouble       *out)
{
	gdouble l;

	if (v == NULL || !lrg_destruction_all_finite (v, 3))
		return FALSE;
	l = len3 (v);
	if (!(l > 1.0e-12))
		return FALSE;
	out[0] = v[0] / l;
	out[1] = v[1] / l;
	out[2] = v[2] / l;
	return TRUE;
}

/* positive:
 * TRUE for a finite value > 0. */
static gboolean
positive (gdouble v)
{
	return isfinite (v) && v > 0.0;
}

/* ==========================================================================
 * Construction
 * ========================================================================== */

LrgDamageEvent *
lrg_damage_event_new (LrgDamageKind kind,
                      LrgDamageType type)
{
	LrgDamageEvent *self = g_new0 (LrgDamageEvent, 1);

	self->kind = kind;
	self->type = type;
	self->falloff = LRG_DAMAGE_FALLOFF_LINEAR;
	self->direction[1] = -1.0;
	self->radius = 1.0;
	return self;
}

LrgDamageEvent *
lrg_damage_event_new_impact (const gdouble *position,
                             const gdouble *direction,
                             gdouble        impulse,
                             gdouble        speed,
                             gdouble        radius)
{
	LrgDamageEvent *self;
	gdouble dir[3];

	g_return_val_if_fail (position != NULL, NULL);

	if (!lrg_destruction_all_finite (position, 3) || !normalize_into (direction, dir) ||
	    !positive (impulse) || !positive (speed) || !positive (radius))
		return NULL;

	self = lrg_damage_event_new (LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_BLUNT);
	memcpy (self->position, position, sizeof (self->position));
	memcpy (self->direction, dir, sizeof (self->direction));
	self->falloff = LRG_DAMAGE_FALLOFF_QUADRATIC;
	self->radius = radius;
	self->impulse = impulse;
	/* kinetic energy of the blow: E = p v / 2 */
	self->energy = 0.5 * impulse * speed;
	return self;
}

LrgDamageEvent *
lrg_damage_event_new_explosion (const gdouble *position,
                                gdouble        radius,
                                gdouble        energy)
{
	LrgDamageEvent *self;

	g_return_val_if_fail (position != NULL, NULL);

	if (!lrg_destruction_all_finite (position, 3) || !positive (radius) || !positive (energy))
		return NULL;

	self = lrg_damage_event_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST);
	memcpy (self->position, position, sizeof (self->position));
	self->direction[0] = 0.0;
	self->direction[1] = 0.0;
	self->direction[2] = 0.0;
	self->falloff = LRG_DAMAGE_FALLOFF_INVERSE_SQUARE;
	self->radius = radius;
	self->energy = energy;
	/* the momentum E gives a 1 kg piece: p = sqrt (2 m E) */
	self->impulse = sqrt (2.0 * energy);
	return self;
}

LrgDamageEvent *
lrg_damage_event_new_projectile (const gdouble *origin,
                                 const gdouble *direction,
                                 gdouble        mass,
                                 gdouble        speed,
                                 gdouble        radius,
                                 gdouble        range)
{
	LrgDamageEvent *self;
	gdouble dir[3];

	g_return_val_if_fail (origin != NULL, NULL);

	if (!lrg_destruction_all_finite (origin, 3) || !normalize_into (direction, dir) ||
	    !positive (mass) || !positive (speed) || !positive (radius) || !positive (range))
		return NULL;

	self = lrg_damage_event_new (LRG_DAMAGE_KIND_PROJECTILE, LRG_DAMAGE_TYPE_PIERCE);
	memcpy (self->position, origin, sizeof (self->position));
	memcpy (self->direction, dir, sizeof (self->direction));
	self->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
	self->radius = radius;
	self->length = range;
	self->energy = 0.5 * mass * speed * speed;
	self->impulse = mass * speed;
	return self;
}

LrgDamageEvent *
lrg_damage_event_new_crush (const gdouble *position,
                            const gdouble *direction,
                            gdouble        force,
                            gdouble        radius)
{
	LrgDamageEvent *self;
	gdouble dir[3];

	g_return_val_if_fail (position != NULL, NULL);

	if (!lrg_destruction_all_finite (position, 3) || !normalize_into (direction, dir) ||
	    !positive (force) || !positive (radius))
		return NULL;

	self = lrg_damage_event_new (LRG_DAMAGE_KIND_CRUSH, LRG_DAMAGE_TYPE_CRUSH);
	memcpy (self->position, position, sizeof (self->position));
	memcpy (self->direction, dir, sizeof (self->direction));
	self->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
	self->radius = radius;
	self->force = force;
	return self;
}

LrgDamageEvent *
lrg_damage_event_new_slice (const gdouble *position,
                            const gdouble *normal,
                            gdouble        radius,
                            gdouble        energy)
{
	LrgDamageEvent *self;
	gdouble n[3];

	g_return_val_if_fail (position != NULL, NULL);

	if (!lrg_destruction_all_finite (position, 3) || !normalize_into (normal, n) ||
	    !positive (radius) || !positive (energy))
		return NULL;

	self = lrg_damage_event_new (LRG_DAMAGE_KIND_SLICE, LRG_DAMAGE_TYPE_CUT);
	memcpy (self->position, position, sizeof (self->position));
	memcpy (self->direction, n, sizeof (self->direction));
	self->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
	self->radius = radius;
	self->energy = energy;
	return self;
}

LrgDamageEvent *
lrg_damage_event_copy (const LrgDamageEvent *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_memdup2 (self, sizeof (LrgDamageEvent));
}

void
lrg_damage_event_free (LrgDamageEvent *self)
{
	g_free (self);
}

/* bits_equal:
 * Bit-for-bit comparison of two doubles (so -0 != 0 and NaN == NaN with
 * the same payload, which is what a replay check wants). */
static gboolean
bits_equal (gdouble a,
            gdouble b)
{
	return memcmp (&a, &b, sizeof (gdouble)) == 0;
}

gboolean
lrg_damage_event_equal (const LrgDamageEvent *a,
                        const LrgDamageEvent *b)
{
	guint i;

	g_return_val_if_fail (a != NULL, FALSE);
	g_return_val_if_fail (b != NULL, FALSE);

	if (a->kind != b->kind || a->type != b->type || a->falloff != b->falloff ||
	    a->instigator != b->instigator || a->seed != b->seed || a->tick != b->tick)
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		if (!bits_equal (a->position[i], b->position[i]) ||
		    !bits_equal (a->direction[i], b->direction[i]))
			return FALSE;
	}
	return bits_equal (a->radius, b->radius) && bits_equal (a->length, b->length) &&
	       bits_equal (a->energy, b->energy) && bits_equal (a->impulse, b->impulse) &&
	       bits_equal (a->force, b->force);
}

/* invalid:
 * Sets an INVALID_ARGUMENT error naming @field. */
static gboolean
invalid (GError      **error,
         const gchar  *field,
         const gchar  *problem)
{
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	             "damage event %s: %s", field, problem);
	return FALSE;
}

gboolean
lrg_damage_event_validate (const LrgDamageEvent  *self,
                           GError               **error)
{
	gdouble l;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((guint) self->kind > LRG_DAMAGE_KIND_SLICE)
		return invalid (error, "kind", "unknown kind");
	if ((guint) self->type >= LRG_DAMAGE_TYPE_COUNT)
		return invalid (error, "type", "unknown damage type");
	if ((guint) self->falloff > LRG_DAMAGE_FALLOFF_INVERSE_SQUARE)
		return invalid (error, "falloff", "unknown falloff");
	if (!lrg_destruction_all_finite (self->position, 3))
		return invalid (error, "position", "not finite");
	if (!lrg_destruction_all_finite (self->direction, 3))
		return invalid (error, "direction", "not finite");
	l = len3 (self->direction);
	if (fabs (l - 1.0) > 1.0e-6 && !(self->kind == LRG_DAMAGE_KIND_EXPLOSION && l == 0.0))
		return invalid (error, "direction", "not a unit vector");
	if (!positive (self->radius))
		return invalid (error, "radius", "must be finite and > 0");
	if (self->kind == LRG_DAMAGE_KIND_PROJECTILE ? !positive (self->length)
	                                            : self->length != 0.0)
		return invalid (error, "length", "must be > 0 for a projectile and 0 otherwise");
	if (!isfinite (self->energy) || self->energy < 0.0)
		return invalid (error, "energy", "must be finite and >= 0");
	if (!isfinite (self->impulse) || self->impulse < 0.0)
		return invalid (error, "impulse", "must be finite and >= 0");
	if (!isfinite (self->force) || self->force < 0.0)
		return invalid (error, "force", "must be finite and >= 0");
	return TRUE;
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

gdouble
lrg_damage_event_falloff_at (const LrgDamageEvent *self,
                             gdouble               distance)
{
	gdouble t;

	g_return_val_if_fail (self != NULL, 0.0);

	if (!isfinite (distance) || !(self->radius > 0.0) || distance >= self->radius)
		return 0.0;
	if (distance < 0.0)
		distance = 0.0;
	t = distance / self->radius;
	switch (self->falloff)
	{
	case LRG_DAMAGE_FALLOFF_CONSTANT:
		return 1.0;
	case LRG_DAMAGE_FALLOFF_LINEAR:
		return 1.0 - t;
	case LRG_DAMAGE_FALLOFF_QUADRATIC:
		return (1.0 - t) * (1.0 - t);
	case LRG_DAMAGE_FALLOFF_INVERSE_SQUARE:
		return 1.0 / (1.0 + 16.0 * t * t);
	default:
		return 0.0;
	}
}

gdouble
lrg_damage_event_distance_to (const LrgDamageEvent *self,
                              const gdouble        *point)
{
	gdouble d[3];

	g_return_val_if_fail (self != NULL, G_MAXDOUBLE);
	g_return_val_if_fail (point != NULL, G_MAXDOUBLE);

	d[0] = point[0] - self->position[0];
	d[1] = point[1] - self->position[1];
	d[2] = point[2] - self->position[2];

	switch (self->kind)
	{
	case LRG_DAMAGE_KIND_PROJECTILE:
		{
			/* closest point on the flight segment */
			gdouble t = dot3 (d, self->direction);
			gdouble c[3];

			t = CLAMP (t, 0.0, self->length);
			c[0] = d[0] - self->direction[0] * t;
			c[1] = d[1] - self->direction[1] * t;
			c[2] = d[2] - self->direction[2] * t;
			return len3 (c);
		}
	case LRG_DAMAGE_KIND_SLICE:
		{
			/* thin disc: in-plane radius versus a stretched plane distance */
			gdouble h = dot3 (d, self->direction);
			gdouble r[3];
			gdouble in_plane;

			r[0] = d[0] - self->direction[0] * h;
			r[1] = d[1] - self->direction[1] * h;
			r[2] = d[2] - self->direction[2] * h;
			in_plane = len3 (r);
			return MAX (in_plane, SLICE_THINNESS * fabs (h));
		}
	case LRG_DAMAGE_KIND_IMPACT:
	case LRG_DAMAGE_KIND_EXPLOSION:
	case LRG_DAMAGE_KIND_CRUSH:
	default:
		return len3 (d);
	}
}

gdouble
lrg_damage_event_energy_at (const LrgDamageEvent *self,
                            const gdouble        *point)
{
	g_return_val_if_fail (self != NULL, 0.0);
	g_return_val_if_fail (point != NULL, 0.0);

	return self->energy * lrg_damage_event_falloff_at (self, lrg_damage_event_distance_to (self, point));
}

void
lrg_damage_event_impulse_at (const LrgDamageEvent *self,
                             const gdouble        *point,
                             gdouble              *out)
{
	gdouble f;
	gdouble dir[3];

	g_return_if_fail (self != NULL);
	g_return_if_fail (point != NULL);
	g_return_if_fail (out != NULL);

	out[0] = out[1] = out[2] = 0.0;
	f = lrg_damage_event_falloff_at (self, lrg_damage_event_distance_to (self, point)) * self->impulse;
	if (f <= 0.0)
		return;

	if (self->kind == LRG_DAMAGE_KIND_EXPLOSION)
	{
		gdouble d[3];

		/* radially outwards; straight up for a piece at the very centre */
		d[0] = point[0] - self->position[0];
		d[1] = point[1] - self->position[1];
		d[2] = point[2] - self->position[2];
		if (!normalize_into (d, dir))
		{
			dir[0] = 0.0;
			dir[1] = 1.0;
			dir[2] = 0.0;
		}
	}
	else
	{
		dir[0] = self->direction[0];
		dir[1] = self->direction[1];
		dir[2] = self->direction[2];
	}
	out[0] = dir[0] * f;
	out[1] = dir[1] * f;
	out[2] = dir[2] * f;
}

void
lrg_damage_event_get_bounds (const LrgDamageEvent *self,
                             gdouble              *min,
                             gdouble              *max)
{
	guint i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (min != NULL);
	g_return_if_fail (max != NULL);

	if (self->kind == LRG_DAMAGE_KIND_PROJECTILE)
	{
		/* the swept sphere of the flight segment */
		for (i = 0; i < 3; i++)
		{
			gdouble a = self->position[i];
			gdouble b = self->position[i] + self->direction[i] * self->length;

			min[i] = MIN (a, b) - self->radius;
			max[i] = MAX (a, b) + self->radius;
		}
		return;
	}
	/* every other kind stays inside the sphere of its radius */
	for (i = 0; i < 3; i++)
	{
		min[i] = self->position[i] - self->radius;
		max[i] = self->position[i] + self->radius;
	}
}

guint64
lrg_damage_event_derive_seed (const LrgDamageEvent *self,
                              guint64               salt)
{
	guint64 h;

	g_return_val_if_fail (self != NULL, 0);

	/* the event's own seed, its kind and where it happened, then the salt */
	h = lrg_destruction_fnv1a (LRG_DESTRUCTION_FNV_BASIS, &self->seed, sizeof (self->seed));
	h = lrg_destruction_fnv1a (h, &self->kind, sizeof (self->kind));
	h = lrg_destruction_fnv1a (h, self->position, sizeof (self->position));
	return lrg_destruction_mix64 (h ^ lrg_destruction_mix64 (salt));
}

/* ==========================================================================
 * Wire record
 * ========================================================================== */

static void
put_u64 (guint8  *p,
         guint64  v)
{
	guint i;

	for (i = 0; i < 8; i++)
		p[i] = (guint8) (v >> (8 * i));
}

static guint64
get_u64 (const guint8 *p)
{
	guint64 v = 0;
	guint   i;

	for (i = 0; i < 8; i++)
		v |= ((guint64) p[i]) << (8 * i);
	return v;
}

static void
put_f64 (guint8  *p,
         gdouble  v)
{
	guint64 bits;

	memcpy (&bits, &v, sizeof (bits));
	put_u64 (p, bits);
}

static gdouble
get_f64 (const guint8 *p)
{
	guint64 bits = get_u64 (p);
	gdouble v;

	memcpy (&v, &bits, sizeof (v));
	return v;
}

GBytes *
lrg_damage_event_to_bytes (const LrgDamageEvent *self)
{
	guint8 *b;
	guint   i;

	g_return_val_if_fail (self != NULL, NULL);

	b = g_malloc0 (LRG_DAMAGE_EVENT_BYTES);
	memcpy (b + OFF_MAGIC, "LRDE", 4);
	b[OFF_VERSION] = (guint8) LRG_DESTRUCTION_FORMAT_VERSION;
	b[OFF_KIND] = (guint8) self->kind;
	b[OFF_TYPE] = (guint8) self->type;
	b[OFF_FALLOFF] = (guint8) self->falloff;
	for (i = 0; i < 3; i++)
	{
		put_f64 (b + OFF_POSITION + 8 * i, self->position[i]);
		put_f64 (b + OFF_DIRECTION + 8 * i, self->direction[i]);
	}
	put_f64 (b + OFF_RADIUS, self->radius);
	put_f64 (b + OFF_LENGTH, self->length);
	put_f64 (b + OFF_ENERGY, self->energy);
	put_f64 (b + OFF_IMPULSE, self->impulse);
	put_f64 (b + OFF_FORCE, self->force);
	put_u64 (b + OFF_INSTIGATOR, self->instigator);
	put_u64 (b + OFF_SEED, self->seed);
	put_u64 (b + OFF_TICK, self->tick);
	put_u64 (b + OFF_CHECKSUM,
	         lrg_destruction_fnv1a (LRG_DESTRUCTION_FNV_BASIS, b, OFF_CHECKSUM));
	return g_bytes_new_take (b, LRG_DAMAGE_EVENT_BYTES);
}

LrgDamageEvent *
lrg_damage_event_new_from_bytes (GBytes  *bytes,
                                 GError **error)
{
	g_autoptr(LrgDamageEvent) self = NULL;
	const guint8 *b;
	gsize         n = 0;
	guint         i;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* framing: size, magic, checksum, version */
	b = g_bytes_get_data (bytes, &n);
	if (n != LRG_DAMAGE_EVENT_BYTES)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		             "damage event record is %" G_GSIZE_FORMAT " bytes, expected %d",
		             n, LRG_DAMAGE_EVENT_BYTES);
		return NULL;
	}
	if (memcmp (b + OFF_MAGIC, "LRDE", 4) != 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "damage event record: bad magic");
		return NULL;
	}
	if (get_u64 (b + OFF_CHECKSUM) != lrg_destruction_fnv1a (LRG_DESTRUCTION_FNV_BASIS, b, OFF_CHECKSUM))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "damage event record: checksum mismatch");
		return NULL;
	}
	if (b[OFF_VERSION] != LRG_DESTRUCTION_FORMAT_VERSION)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION,
		             "damage event record version %u is not supported (expected %d)",
		             (guint) b[OFF_VERSION], LRG_DESTRUCTION_FORMAT_VERSION);
		return NULL;
	}

	/* fields */
	self = g_new0 (LrgDamageEvent, 1);
	self->kind = (LrgDamageKind) b[OFF_KIND];
	self->type = (LrgDamageType) b[OFF_TYPE];
	self->falloff = (LrgDamageFalloff) b[OFF_FALLOFF];
	for (i = 0; i < 3; i++)
	{
		self->position[i] = get_f64 (b + OFF_POSITION + 8 * i);
		self->direction[i] = get_f64 (b + OFF_DIRECTION + 8 * i);
	}
	self->radius = get_f64 (b + OFF_RADIUS);
	self->length = get_f64 (b + OFF_LENGTH);
	self->energy = get_f64 (b + OFF_ENERGY);
	self->impulse = get_f64 (b + OFF_IMPULSE);
	self->force = get_f64 (b + OFF_FORCE);
	self->instigator = get_u64 (b + OFF_INSTIGATOR);
	self->seed = get_u64 (b + OFF_SEED);
	self->tick = get_u64 (b + OFF_TICK);

	if (!lrg_damage_event_validate (self, error))
		return NULL;
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * LrgDamageResult
 * ========================================================================== */

LrgDamageResult *
lrg_damage_result_copy (const LrgDamageResult *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_memdup2 (self, sizeof (LrgDamageResult));
}

void
lrg_damage_result_free (LrgDamageResult *self)
{
	g_free (self);
}

void
lrg_damage_result_init (LrgDamageResult      *self,
                        LrgDestructibleState  state)
{
	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof (*self));
	self->state_before = state;
	self->state_after = state;
}

gboolean
lrg_damage_result_changed (const LrgDamageResult *self)
{
	g_return_val_if_fail (self != NULL, FALSE);

	return self->energy_absorbed > 0.0 || self->pieces_damaged > 0 || self->pieces_broken > 0 ||
	       self->pieces_detached > 0 || self->volume_removed > 0.0 ||
	       self->state_before != self->state_after;
}
