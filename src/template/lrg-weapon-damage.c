/* lrg-weapon-damage.c - What one shot does to the environment
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presets with real energies, deterministic pellet spread, finding where
 * a shot lands and queueing its damage events on a destruction world.
 * Nothing here uses the wall clock, global randomness or C library
 * trigonometry, so the same shot gives the same events on every machine.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_TEMPLATE

#include <math.h>
#include <string.h>

#include "lrg-weapon-damage.h"
#include "../lrg-log.h"
#include "../core/lrg-random-stream.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-destructible.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../destruction/lrg-destructible-tilemap.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-fracture.h"
#include "../tilemap/lrg-tilemap.h"

/* largest spread half angle: its tangent must stay finite */
#define MAX_SPREAD        (1.5)
/* most samples of a tilemap march (the step grows on longer rays) */
#define MAX_MARCH_STEPS   (16384.0)

G_DEFINE_BOXED_TYPE (LrgWeaponDamage, lrg_weapon_damage, lrg_weapon_damage_copy, lrg_weapon_damage_free)

/* ==========================================================================
 * Presets
 * ========================================================================== */

typedef struct
{
	const gchar     *name;
	LrgWeaponDamage  damage;
} Preset;

/*
 * Where the numbers come from. Energies are muzzle (kinetic) energies
 * E = m v² / 2 and impulses are momenta p = m v of the standard loads;
 * explosives use the TNT equivalent at 4.184 MJ/kg and the momentum a
 * 1 kg piece takes from that energy, sqrt (2 E · 1 kg), as
 * lrg_damage_event_new_explosion() does.
 *
 * pistol   9 x 19 mm Parabellum, 124 gr (8.0 g) FMJ at 360 m/s:
 *          0.5 · 0.008 · 360² = 518 J, 2.9 N·s. Effective to about 50 m.
 * rifle    7.62 x 51 mm NATO M80 ball, 147 gr (9.5 g) at 833 m/s:
 *          0.5 · 0.0095 · 833² = 3296 J, 7.9 N·s. Effective to about
 *          800 m; goes through about half a metre of pine or cinder block.
 * shotgun  12 gauge 2¾ inch 00 buckshot: 9 pellets of 54 gr (3.5 g) at
 *          400 m/s: 280 J and 1.4 N·s each (2.5 kJ a shell). The pattern
 *          opens about 2.5 cm a metre: a cone of about 2.5 degrees half
 *          angle (0.0436 rad) is a wide cylinder-bore pattern.
 * rocket   an RPG-class shaped-charge warhead (PG-7VL: 0.73 kg of
 *          OKFOL, relative effectiveness about 1.4): 1 kg of TNT,
 *          4.184 MJ. 3 m blast radius; sighted to 300 m.
 * grenade  M67 fragmentation grenade: 180 g of Composition B (relative
 *          effectiveness 1.33): 0.24 kg of TNT, 1.0 MJ. Thrown 30 m.
 * melee    a 10 lb (4.5 kg) sledgehammer head at 9 m/s:
 *          0.5 · 4.5 · 9² = 182 J, 40.5 N·s.
 *
 * The radii of the bullets (5, 6 and 4 cm) are not calibres: they are
 * how far from the flight line the event reaches, a little more than
 * the hole a bullet tears in masonry.
 */
static const Preset presets[] = {
	{ "pistol",  { LRG_DAMAGE_KIND_PROJECTILE, LRG_DAMAGE_TYPE_PIERCE, LRG_DAMAGE_FALLOFF_CONSTANT,
	               518.0, 2.9, 0.05, 50.0, 0.1, 1, 0.0 } },
	{ "rifle",   { LRG_DAMAGE_KIND_PROJECTILE, LRG_DAMAGE_TYPE_PIERCE, LRG_DAMAGE_FALLOFF_CONSTANT,
	               3300.0, 7.9, 0.06, 800.0, 0.5, 1, 0.0 } },
	{ "shotgun", { LRG_DAMAGE_KIND_PROJECTILE, LRG_DAMAGE_TYPE_PIERCE, LRG_DAMAGE_FALLOFF_CONSTANT,
	               280.0, 1.4, 0.04, 40.0, 0.05, 9, 0.0436 } },
	{ "rocket",  { LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE,
	               4.184e6, 2893.0, 3.0, 300.0, 0.0, 1, 0.0 } },
	{ "grenade", { LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST, LRG_DAMAGE_FALLOFF_INVERSE_SQUARE,
	               1.0e6, 1414.0, 2.5, 30.0, 0.0, 1, 0.0 } },
	{ "melee",   { LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_BLUNT, LRG_DAMAGE_FALLOFF_QUADRATIC,
	               182.0, 40.5, 0.4, 2.0, 0.0, 1, 0.0 } }
};

static const gchar * const preset_names[] = {
	"pistol", "rifle", "shotgun", "rocket", "grenade", "melee", NULL
};

LrgWeaponDamage *
lrg_weapon_damage_new (void)
{
	return lrg_weapon_damage_new_preset ("rifle", NULL);
}

LrgWeaponDamage *
lrg_weapon_damage_new_preset (const gchar  *preset,
                              GError      **error)
{
	guint i;

	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	for (i = 0; preset != NULL && i < G_N_ELEMENTS (presets); i++)
	{
		if (strcmp (presets[i].name, preset) == 0)
			return lrg_weapon_damage_copy (&presets[i].damage);
	}
	lrg_debug (LRG_LOG_DOMAIN_TEMPLATE, "weapon damage: unknown preset '%s'", preset != NULL ? preset : "(null)");
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND, "unknown weapon damage preset '%s'",
	             preset != NULL ? preset : "(null)");
	return NULL;
}

const gchar * const *
lrg_weapon_damage_list_presets (void)
{
	return preset_names;
}

LrgWeaponDamage *
lrg_weapon_damage_copy (const LrgWeaponDamage *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return (LrgWeaponDamage *) g_memdup2 (self, sizeof *self);
}

void
lrg_weapon_damage_free (LrgWeaponDamage *self)
{
	g_free (self);
}

gboolean
lrg_weapon_damage_equal (const LrgWeaponDamage *a,
                         const LrgWeaponDamage *b)
{
	g_return_val_if_fail (a != NULL, FALSE);
	g_return_val_if_fail (b != NULL, FALSE);

	/* field by field: the struct has padding memcmp() would read */
	return a->kind == b->kind && a->type == b->type && a->falloff == b->falloff && a->energy == b->energy &&
	       a->impulse == b->impulse && a->radius == b->radius && a->range == b->range &&
	       a->penetration == b->penetration && a->pellets == b->pellets && a->spread == b->spread;
}

static gboolean
invalid (GError      **error,
         const gchar  *what)
{
	lrg_debug (LRG_LOG_DOMAIN_TEMPLATE, "weapon damage: %s", what);
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, what);
	return FALSE;
}

gboolean
lrg_weapon_damage_validate (const LrgWeaponDamage  *self,
                            GError                **error)
{
	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->kind != LRG_DAMAGE_KIND_PROJECTILE && self->kind != LRG_DAMAGE_KIND_EXPLOSION &&
	    self->kind != LRG_DAMAGE_KIND_IMPACT)
		return invalid (error, "kind must be projectile, explosion or impact");
	if ((gint) self->type < (gint) LRG_DAMAGE_TYPE_BLUNT || (gint) self->type > (gint) LRG_DAMAGE_TYPE_ELECTRIC)
		return invalid (error, "type is not a damage type");
	if ((gint) self->falloff < (gint) LRG_DAMAGE_FALLOFF_CONSTANT ||
	    (gint) self->falloff > (gint) LRG_DAMAGE_FALLOFF_INVERSE_SQUARE)
		return invalid (error, "falloff is not a damage falloff");
	if (!isfinite (self->energy) || self->energy < 0.0)
		return invalid (error, "energy must be at least 0");
	if (!isfinite (self->impulse) || self->impulse < 0.0)
		return invalid (error, "impulse must be at least 0");
	if (!isfinite (self->radius) || self->radius <= 0.0)
		return invalid (error, "radius must be above 0");
	if (!isfinite (self->range) || self->range <= 0.0)
		return invalid (error, "range must be above 0");
	if (!isfinite (self->penetration) || self->penetration < 0.0)
		return invalid (error, "penetration must be at least 0");
	if (self->pellets < 1 || self->pellets > LRG_WEAPON_DAMAGE_MAX_PELLETS)
		return invalid (error, "pellets must be 1..64");
	if (!isfinite (self->spread) || self->spread < 0.0 || self->spread > MAX_SPREAD)
		return invalid (error, "spread must be 0..1.5 rad");
	return TRUE;
}

/* ==========================================================================
 * Pellets
 * ========================================================================== */

/* normalize3:
 * @v scaled to length 1 into @out; FALSE for a zero or non-finite one. */
static gboolean
normalize3 (const gdouble *v,
            gdouble       *out)
{
	gdouble len2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
	gdouble len;

	if (!isfinite (len2) || len2 <= 0.0)
	{
		out[0] = out[1] = out[2] = 0.0;
		return FALSE;
	}
	len = sqrt (len2);
	out[0] = v[0] / len;
	out[1] = v[1] / len;
	out[2] = v[2] / len;
	return TRUE;
}

gboolean
lrg_weapon_damage_get_pellet_direction (const LrgWeaponDamage *self,
                                        const gdouble         *direction,
                                        guint64                seed,
                                        guint                  pellet,
                                        gdouble               *out)
{
	g_autoptr(LrgRandomStream) rng = NULL;
	gdouble                    d[3];
	gdouble                    axis[3] = { 0.0, 0.0, 0.0 };
	gdouble                    u[3];
	gdouble                    v[3];
	gdouble                    tilted[3];
	gdouble                    x = 0.0;
	gdouble                    y = 0.0;
	gdouble                    tangent;
	guint                      smallest;
	guint                      tries;
	guint                      k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (direction != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (!normalize3 (direction, d))
	{
		out[0] = out[1] = out[2] = 0.0;
		return FALSE;
	}
	if (!(self->spread > 0.0) || self->spread > MAX_SPREAD)
	{
		for (k = 0; k < 3; k++)
			out[k] = d[k];
		return TRUE;
	}

	/* two unit vectors across the aim line: the world axis the aim line
	 * leans on least, crossed with it, and the cross of the two */
	smallest = 0;
	for (k = 1; k < 3; k++)
	{
		if (fabs (d[k]) < fabs (d[smallest]))
			smallest = k;
	}
	axis[smallest] = 1.0;
	u[0] = d[1] * axis[2] - d[2] * axis[1];
	u[1] = d[2] * axis[0] - d[0] * axis[2];
	u[2] = d[0] * axis[1] - d[1] * axis[0];
	normalize3 (u, u);
	v[0] = d[1] * u[2] - d[2] * u[1];
	v[1] = d[2] * u[0] - d[0] * u[2];
	v[2] = d[0] * u[1] - d[1] * u[0];

	/* a uniform point of the unit disc by rejection (no trigonometry):
	 * a square sample is inside the disc with chance pi / 4, so 32 tries
	 * fail once in 10^21 shots; the centre is used then */
	rng = lrg_random_stream_new (seed, (guint64) pellet);
	for (tries = 0; tries < 32; tries++)
	{
		x = 2.0 * lrg_random_stream_next_double (rng) - 1.0;
		y = 2.0 * lrg_random_stream_next_double (rng) - 1.0;
		if (x * x + y * y <= 1.0)
			break;
		x = y = 0.0;
	}

	/* the disc sits one unit down the aim line and has the radius
	 * tan (spread): the cone's cross section there */
	tangent = lrg_det_sin (self->spread) / lrg_det_cos (self->spread);
	for (k = 0; k < 3; k++)
		tilted[k] = d[k] + tangent * (x * u[k] + y * v[k]);
	return normalize3 (tilted, out);
}

/* pellet_seed:
 * The event seed of one pellet: splitmix64 of the shot seed and the
 * pellet index, so pellets of one shot break things differently. */
static guint64
pellet_seed (guint64 seed,
             guint   pellet)
{
	guint64 z = seed + G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) * ((guint64) pellet + 1);

	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return z ^ (z >> 31);
}

/* make_pellet_event:
 * The event of one pellet flying from @origin along the unit @dir, that
 * first meets something @hit_distance away (when @hit). Lengths are
 * scaled by @upm world units a metre. NULL when the pellet does nothing
 * (a blow that reaches nothing). */
static LrgDamageEvent *
make_pellet_event (const LrgWeaponDamage *self,
                   const gdouble         *origin,
                   const gdouble         *dir,
                   gboolean               hit,
                   gdouble                hit_distance,
                   gdouble                upm,
                   guint64                seed,
                   guint64                instigator)
{
	LrgDamageEvent *event;
	gdouble         radius = self->radius * upm;
	gdouble         range = self->range * upm;
	gdouble         start = 0.0;
	guint           k;

	event = lrg_damage_event_new (self->kind, self->type);
	event->falloff = self->falloff;
	event->radius = radius;
	event->energy = self->energy;
	event->impulse = self->impulse;
	event->force = 0.0;
	event->length = 0.0;
	event->instigator = instigator;
	event->seed = seed;
	for (k = 0; k < 3; k++)
		event->direction[k] = dir[k];

	switch (self->kind)
	{
	case LRG_DAMAGE_KIND_PROJECTILE:
		if (hit)
		{
			/* from one radius before the surface to the penetration
			 * depth behind it, inside the range */
			gdouble end = MIN (hit_distance + self->penetration * upm, range);

			start = MAX (hit_distance - radius, 0.0);
			if (end <= start)
				end = start + radius;
			event->length = end - start;
		}
		else
		{
			event->length = range;
		}
		break;
	case LRG_DAMAGE_KIND_EXPLOSION:
		start = hit ? hit_distance : range;
		break;
	case LRG_DAMAGE_KIND_IMPACT:
	default:
		if (!hit)
		{
			lrg_damage_event_free (event);
			return NULL;
		}
		start = hit_distance;
		break;
	}
	for (k = 0; k < 3; k++)
		event->position[k] = origin[k] + dir[k] * start;
	if (!lrg_damage_event_validate (event, NULL))
	{
		lrg_damage_event_free (event);
		return NULL;
	}
	return event;
}

GPtrArray *
lrg_weapon_damage_make_events (const LrgWeaponDamage *self,
                               const gdouble         *origin,
                               const gdouble         *direction,
                               guint64                seed,
                               guint64                instigator)
{
	GPtrArray *events;
	guint      p;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (origin != NULL, NULL);
	g_return_val_if_fail (direction != NULL, NULL);

	if (!lrg_weapon_damage_validate (self, NULL))
		return NULL;
	events = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
	for (p = 0; p < self->pellets; p++)
	{
		LrgDamageEvent *event;
		gdouble         dir[3];

		if (!lrg_weapon_damage_get_pellet_direction (self, direction, seed, p, dir))
		{
			g_ptr_array_unref (events);
			return NULL;
		}
		/* nothing is known about the world: a bullet flies its whole
		 * range, a blast or blow happens at the origin */
		event = make_pellet_event (self, origin, dir, self->kind != LRG_DAMAGE_KIND_PROJECTILE, 0.0, 1.0,
		                           pellet_seed (seed, p), instigator);
		if (event != NULL)
			g_ptr_array_add (events, event);
	}
	return events;
}

/* ==========================================================================
 * Finding what a shot meets
 * ========================================================================== */

/* ray_box:
 * The slab test of the ray @o + t @d against the box (@lo, @hi) in the
 * first @dims axes: the interval of t inside the box. FALSE when the
 * ray misses it or the box lies behind the origin. */
static gboolean
ray_box (const gdouble *o,
         const gdouble *d,
         const gdouble *lo,
         const gdouble *hi,
         guint          dims,
         gdouble       *t_enter,
         gdouble       *t_exit)
{
	gdouble t0 = -G_MAXDOUBLE;
	gdouble t1 = G_MAXDOUBLE;
	guint   k;

	for (k = 0; k < dims; k++)
	{
		if (d[k] == 0.0)
		{
			/* parallel to this pair of faces: inside the slab or never */
			if (o[k] < lo[k] || o[k] > hi[k])
				return FALSE;
		}
		else
		{
			gdouble a = (lo[k] - o[k]) / d[k];
			gdouble b = (hi[k] - o[k]) / d[k];

			if (a > b)
			{
				gdouble swap = a;

				a = b;
				b = swap;
			}
			t0 = MAX (t0, a);
			t1 = MIN (t1, b);
			if (t0 > t1)
				return FALSE;
		}
	}
	if (t1 < 0.0)
		return FALSE;
	*t_enter = t0;
	*t_exit = t1;
	return TRUE;
}

/* trace_mesh:
 * The nearest standing or falling chunk of @mesh along the ray: each
 * chunk's box in its own (rotated) frame. */
static gboolean
trace_mesh (LrgDestructibleMesh *mesh,
            const gdouble       *o,
            const gdouble       *d,
            gdouble              max_distance,
            gdouble             *distance)
{
	guint    n = lrg_destructible_mesh_get_chunk_count (mesh);
	gboolean found = FALSE;
	guint    i;

	for (i = 0; i < n; i++)
	{
		const LrgFractureChunk *chunk;
		gfloat                  m[16];
		gfloat                  blo[3];
		gfloat                  bhi[3];
		gfloat                  com[3];
		gdouble                 lo[3];
		gdouble                 hi[3];
		gdouble                 lo_o[3];
		gdouble                 lo_d[3];
		gdouble                 rel[3];
		gdouble                 t0;
		gdouble                 t1;
		guint                   k;

		/* the matrix places the chunk's mesh centred on its centre of
		 * mass; a gone chunk has none */
		if (!lrg_destructible_mesh_get_chunk_matrix (mesh, i, m))
			continue;
		chunk = lrg_destructible_mesh_get_chunk (mesh, i, NULL);
		if (chunk == NULL)
			continue;
		lrg_fracture_chunk_get_bounds (chunk, blo, bhi);
		lrg_fracture_chunk_get_center_of_mass (chunk, com);
		for (k = 0; k < 3; k++)
		{
			lo[k] = (gdouble) blo[k] - (gdouble) com[k];
			hi[k] = (gdouble) bhi[k] - (gdouble) com[k];
			rel[k] = o[k] - (gdouble) m[12 + k];
		}
		/* into the chunk's frame: the rotation's transpose (its columns
		 * are m[0..2], m[4..6], m[8..10]) */
		for (k = 0; k < 3; k++)
		{
			lo_o[k] = (gdouble) m[4 * k] * rel[0] + (gdouble) m[4 * k + 1] * rel[1] + (gdouble) m[4 * k + 2] * rel[2];
			lo_d[k] = (gdouble) m[4 * k] * d[0] + (gdouble) m[4 * k + 1] * d[1] + (gdouble) m[4 * k + 2] * d[2];
		}
		if (!ray_box (lo_o, lo_d, lo, hi, 3, &t0, &t1))
			continue;
		t0 = MAX (t0, 0.0);
		if (t0 <= max_distance && (!found || t0 < *distance))
		{
			*distance = t0;
			found = TRUE;
		}
	}
	return found;
}

/* trace_tilemap:
 * The first solid tile of @tiles along the ray in the XY plane: a march
 * in quarter-tile steps between the ray's entry into and exit from the
 * map (@t0, @t1). The map's cell (0, 0) has its corner at the origin. */
static gboolean
trace_tilemap (LrgDestructibleTilemap *tiles,
               const gdouble          *o,
               const gdouble          *d,
               gdouble                 t0,
               gdouble                 t1,
               gdouble                *distance)
{
	LrgTilemap *map = lrg_destructible_tilemap_get_tilemap (tiles);
	gdouble     cw = (gdouble) lrg_tilemap_get_cell_width (map);
	gdouble     ch = (gdouble) lrg_tilemap_get_cell_height (map);
	gdouble     step;
	gdouble     t;

	if (!(cw > 0.0) || !(ch > 0.0) || !(t1 >= t0))
		return FALSE;
	step = MIN (cw, ch) * 0.25;
	if ((t1 - t0) / step > MAX_MARCH_STEPS)
		step = (t1 - t0) / MAX_MARCH_STEPS;
	for (t = t0; t <= t1; t += step)
	{
		gint cx = (gint) floor ((o[0] + d[0] * t) / cw);
		gint cy = (gint) floor ((o[1] + d[1] * t) / ch);

		if (lrg_destructible_tilemap_get_health (tiles, cx, cy) > 0.0)
		{
			*distance = t;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lrg_weapon_damage_trace (LrgDestructionWorld *world,
                         const gdouble       *origin,
                         const gdouble       *direction,
                         gdouble              max_distance,
                         gdouble             *distance)
{
	LrgDynamicsWorld *dynamics;
	gdouble           d[3];
	gdouble           best = 0.0;
	gboolean          found = FALSE;
	guint             n;
	guint             i;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), FALSE);
	g_return_val_if_fail (origin != NULL, FALSE);
	g_return_val_if_fail (direction != NULL, FALSE);

	if (distance != NULL)
		*distance = 0.0;
	if (!isfinite (max_distance) || max_distance <= 0.0 || !normalize3 (direction, d) ||
	    !isfinite (origin[0]) || !isfinite (origin[1]) || !isfinite (origin[2]))
		return FALSE;

	/* with physics: whatever body the ray meets first */
	dynamics = lrg_destruction_world_get_dynamics (world);
	if (dynamics != NULL)
	{
		LrgRayHit hit;
		gfloat    fo[3];
		gfloat    fd[3];

		for (i = 0; i < 3; i++)
		{
			fo[i] = (gfloat) origin[i];
			fd[i] = (gfloat) d[i];
		}
		memset (&hit, 0, sizeof hit);
		/* the direction has length 1, so the hit fraction is a distance */
		if (!lrg_dynamics_world_raycast (dynamics, fo, fd, (gfloat) max_distance, 0xffffffffu, G_MAXUINT, &hit))
			return FALSE;
		if (distance != NULL)
			*distance = (gdouble) hit.fraction;
		return TRUE;
	}

	/* without: the destructibles themselves, in registration order (the
	 * nearest wins; of two equally near the earlier one) */
	n = lrg_destruction_world_get_count (world);
	for (i = 0; i < n; i++)
	{
		LrgDestructible *destructible = lrg_destruction_world_get_nth (world, i);
		gboolean         flat = lrg_destructible_get_dimension (destructible) == LRG_DESTRUCTION_DIMENSION_2D;
		gdouble          lo[3];
		gdouble          hi[3];
		gdouble          t0;
		gdouble          t1;
		gdouble          t = 0.0;
		gboolean         got = FALSE;

		lrg_destructible_get_bounds (destructible, lo, hi);
		if (!ray_box (origin, d, lo, hi, flat ? 2 : 3, &t0, &t1) || t0 > max_distance)
			continue;
		if (LRG_IS_DESTRUCTIBLE_MESH (destructible) &&
		    lrg_destructible_mesh_is_prepared (LRG_DESTRUCTIBLE_MESH (destructible)))
		{
			got = trace_mesh (LRG_DESTRUCTIBLE_MESH (destructible), origin, d, max_distance, &t);
		}
		else if (LRG_IS_DESTRUCTIBLE_TILEMAP (destructible))
		{
			got = trace_tilemap (LRG_DESTRUCTIBLE_TILEMAP (destructible), origin, d, MAX (t0, 0.0),
			                     MIN (t1, max_distance), &t);
		}
		else if (t0 >= 0.0)
		{
			/* only its bounds are known: where the ray enters them */
			t = t0;
			got = TRUE;
		}
		if (got && (!found || t < best))
		{
			best = t;
			found = TRUE;
		}
	}
	if (found && distance != NULL)
		*distance = best;
	return found;
}

/* ==========================================================================
 * Firing
 * ========================================================================== */

GPtrArray *
lrg_weapon_damage_fire (const LrgWeaponDamage  *self,
                        LrgDestructionWorld    *world,
                        const gdouble          *origin,
                        const gdouble          *direction,
                        gdouble                 units_per_meter,
                        guint64                 seed,
                        guint64                 instigator,
                        GError                **error)
{
	GPtrArray *events;
	gdouble    aim[3];
	guint      p;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);
	g_return_val_if_fail (origin != NULL, NULL);
	g_return_val_if_fail (direction != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_weapon_damage_validate (self, error))
		return NULL;
	if (!isfinite (units_per_meter) || units_per_meter <= 0.0)
	{
		invalid (error, "units_per_meter must be above 0");
		return NULL;
	}
	if (!isfinite (origin[0]) || !isfinite (origin[1]) || !isfinite (origin[2]) || !normalize3 (direction, aim))
	{
		invalid (error, "the origin must be finite and the direction not zero");
		return NULL;
	}

	events = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_damage_event_free);
	for (p = 0; p < self->pellets; p++)
	{
		LrgDamageEvent *event;
		gdouble         dir[3];
		gdouble         hit_distance = 0.0;
		gboolean        hit;

		if (!lrg_weapon_damage_get_pellet_direction (self, aim, seed, p, dir))
			continue;
		hit = lrg_weapon_damage_trace (world, origin, dir, self->range * units_per_meter, &hit_distance);
		event = make_pellet_event (self, origin, dir, hit, hit_distance, units_per_meter, pellet_seed (seed, p),
		                           instigator);
		if (event == NULL)
			continue;
		if (lrg_destruction_world_queue_damage (world, event, NULL))
			g_ptr_array_add (events, event);
		else
			lrg_damage_event_free (event);
	}
	return events;
}
