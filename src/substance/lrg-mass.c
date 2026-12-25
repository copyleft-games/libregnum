/* lrg-mass.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All sums are kept as mass, first and second moments about the origin of the
 * thing, so that hollow is outer less inner, and are turned into centre and tensor
 * at the end.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mass.h"
#include "lrg-weight-private.h"

G_DEFINE_BOXED_TYPE (LrgMass, lrg_mass, lrg_mass_copy, lrg_mass_free)

GType
lrg_mass_mesh_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_MASS_MESH_CLOSED, "LRG_MASS_MESH_CLOSED", "closed" },
			{ LRG_MASS_MESH_CAPPED, "LRG_MASS_MESH_CAPPED", "capped" },
			{ LRG_MASS_MESH_FLAT, "LRG_MASS_MESH_FLAT", "flat" },
			{ LRG_MASS_MESH_INSIDE_OUT, "LRG_MASS_MESH_INSIDE_OUT", "inside-out" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgMassMesh", values));
	}
	return type;
}

LrgMass *
lrg_mass_new (void)
{
	return g_new0 (LrgMass, 1);
}

LrgMass *
lrg_mass_copy (const LrgMass *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_mass_free (LrgMass *self)
{
	g_free (self);
}

/* ==========================================================================
 * Moments
 * ========================================================================== */

/* which coordinates the six second moments are of */
static const guint pair_a[6] = { 0, 1, 2, 0, 0, 1 };
static const guint pair_b[6] = { 0, 1, 2, 1, 2, 2 };

void
_lrg_moments_add (Moments       *self,
                  const Moments *other,
                  gdouble        factor)
{
	guint k;

	self->volume += factor * other->volume;
	self->m += factor * other->m;
	for (k = 0; k < 3; k++)
		self->x[k] += factor * other->x[k];
	for (k = 0; k < 6; k++)
		self->s[k] += factor * other->s[k];
}

void
_lrg_moments_from_mass (Moments       *self,
                        const LrgMass *mass)
{
	const gdouble half = 0.5 * (mass->inertia[0] + mass->inertia[1] + mass->inertia[2]);
	guint         k;

	self->volume = mass->volume;
	self->m = mass->mass;
	for (k = 0; k < 3; k++)
	{
		self->x[k] = mass->mass * mass->center[k];
		self->s[k] = half - mass->inertia[k];
		self->s[3 + k] = -mass->inertia[3 + k];
	}
	for (k = 0; k < 6; k++)
		self->s[k] += mass->mass * mass->center[pair_a[k]] * mass->center[pair_b[k]];
}

void
_lrg_moments_to_mass (const Moments *self,
                      LrgMass       *mass)
{
	gdouble s[6];
	guint   k;

	memset (mass, 0, sizeof *mass);
	if (!(self->m > 0.0) || !isfinite (self->m))
		return;
	mass->mass = self->m;
	mass->volume = MAX (self->volume, 0.0);
	for (k = 0; k < 3; k++)
		mass->center[k] = self->x[k] / self->m;
	for (k = 0; k < 6; k++)
		s[k] = self->s[k] - self->m * mass->center[pair_a[k]] * mass->center[pair_b[k]];
	for (k = 0; k < 3; k++)
		s[k] = MAX (s[k], 0.0);
	mass->inertia[0] = s[1] + s[2];
	mass->inertia[1] = s[0] + s[2];
	mass->inertia[2] = s[0] + s[1];
	for (k = 3; k < 6; k++)
		mass->inertia[k] = -s[k];
}

/* ==========================================================================
 * Putting together, taking apart
 * ========================================================================== */

void
lrg_mass_init_point (LrgMass       *self,
                     gdouble        mass,
                     const gdouble *position)
{
	guint k;

	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	if (!isfinite (mass) || mass <= 0.0)
		return;
	self->mass = mass;
	for (k = 0; k < 3 && position != NULL; k++)
		self->center[k] = isfinite (position[k]) ? position[k] : 0.0;
}

void
lrg_mass_add (LrgMass       *self,
              const LrgMass *other)
{
	Moments a;
	Moments b;

	g_return_if_fail (self != NULL && other != NULL);
	if (!(other->mass > 0.0))
		return;
	if (!(self->mass > 0.0))
	{
		*self = *other;
		return;
	}
	_lrg_moments_from_mass (&a, self);
	_lrg_moments_from_mass (&b, other);
	_lrg_moments_add (&a, &b, 1.0);
	_lrg_moments_to_mass (&a, self);
}

gboolean
lrg_mass_subtract (LrgMass       *self,
                   const LrgMass *part)
{
	Moments a;
	Moments b;
	LrgMass rest;

	g_return_val_if_fail (self != NULL && part != NULL, FALSE);
	if (!(part->mass > 0.0))
		return TRUE;
	if (!(part->mass < self->mass) || !isfinite (part->mass))
	{
		/* all of it */
		if (part->mass <= self->mass * (1.0 + 1e-9))
		{
			memset (self, 0, sizeof *self);
			return TRUE;
		}
		return FALSE;
	}
	_lrg_moments_from_mass (&a, self);
	_lrg_moments_from_mass (&b, part);
	_lrg_moments_add (&a, &b, -1.0);
	_lrg_moments_to_mass (&a, &rest);
	*self = rest;
	return TRUE;
}

void
lrg_mass_scale (LrgMass *self,
                gdouble  factor)
{
	guint k;

	g_return_if_fail (self != NULL);
	if (!isfinite (factor) || factor < 0.0)
		return;
	self->mass *= factor;
	for (k = 0; k < 6; k++)
		self->inertia[k] *= factor;
}

void
lrg_mass_transform (LrgMass       *self,
                    const gdouble *position,
                    const gdouble *rotation)
{
	guint i;
	guint j;
	guint k;

	g_return_if_fail (self != NULL);
	if (rotation != NULL)
	{
		const gdouble n = rotation[0] * rotation[0] + rotation[1] * rotation[1] + rotation[2] * rotation[2] + rotation[3] * rotation[3];

		if (isfinite (n) && n > 1e-12)
		{
			const gdouble s = 2.0 / n;
			const gdouble x = rotation[0], y = rotation[1], z = rotation[2], w = rotation[3];
			const gdouble r[3][3] = {
				{ 1.0 - s * (y * y + z * z), s * (x * y - w * z), s * (x * z + w * y) },
				{ s * (x * y + w * z), 1.0 - s * (x * x + z * z), s * (y * z - w * x) },
				{ s * (x * z - w * y), s * (y * z + w * x), 1.0 - s * (x * x + y * y) }
			};
			const gdouble t[3][3] = {
				{ self->inertia[0], self->inertia[3], self->inertia[4] },
				{ self->inertia[3], self->inertia[1], self->inertia[5] },
				{ self->inertia[4], self->inertia[5], self->inertia[2] }
			};
			gdouble c[3];
			gdouble u[3][3];

			for (i = 0; i < 3; i++)
			{
				c[i] = r[i][0] * self->center[0] + r[i][1] * self->center[1] + r[i][2] * self->center[2];
				for (j = 0; j < 3; j++)
					for (u[i][j] = 0.0, k = 0; k < 3; k++)
						u[i][j] += r[i][k] * t[k][j];
			}
			for (k = 0; k < 6; k++)
			{
				const guint a = pair_a[k];
				const guint b = pair_b[k];

				self->inertia[k] = u[a][0] * r[b][0] + u[a][1] * r[b][1] + u[a][2] * r[b][2];
			}
			memcpy (self->center, c, sizeof c);
		}
	}
	for (k = 0; k < 3 && position != NULL; k++)
		if (isfinite (position[k]))
			self->center[k] += position[k];
}

gdouble
lrg_mass_get_inertia_about (const LrgMass *self,
                            const gdouble *point,
                            const gdouble *axis)
{
	const gdouble *t = self->inertia;
	gdouble        n[3];
	gdouble        d[3];
	gdouble        length;
	gdouble        along;
	guint          k;

	g_return_val_if_fail (self != NULL && point != NULL && axis != NULL, 0.0);
	length = sqrt (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (!(length > 0.0) || !isfinite (length))
		return 0.0;
	for (k = 0; k < 3; k++)
	{
		n[k] = axis[k] / length;
		d[k] = self->center[k] - point[k];
	}
	along = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
	return n[0] * n[0] * t[0] + n[1] * n[1] * t[1] + n[2] * n[2] * t[2] +
	       2.0 * (n[0] * n[1] * t[3] + n[0] * n[2] * t[4] + n[1] * n[2] * t[5]) +
	       self->mass * (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - along * along);
}

gboolean
lrg_mass_is_real (const LrgMass *self)
{
	const gdouble *t;
	gdouble        s[6];
	gdouble        room;
	guint          k;

	g_return_val_if_fail (self != NULL, FALSE);
	if (!isfinite (self->mass) || !(self->mass > 0.0))
		return FALSE;
	for (k = 0; k < 6; k++)
		if (!isfinite (self->inertia[k]) || (k < 3 && !isfinite (self->center[k])))
			return FALSE;
	/* the second moments about the centre must not be negative any way */
	t = self->inertia;
	s[0] = 0.5 * (t[1] + t[2] - t[0]);
	s[1] = 0.5 * (t[0] + t[2] - t[1]);
	s[2] = 0.5 * (t[0] + t[1] - t[2]);
	s[3] = -t[3];
	s[4] = -t[4];
	s[5] = -t[5];
	room = 1e-9 * (t[0] + t[1] + t[2]);
	if (s[0] < -room || s[1] < -room || s[2] < -room || !(t[0] + t[1] + t[2] >= 0.0))
		return FALSE;
	if (s[0] * s[1] - s[3] * s[3] < -room * room * 1e3 - room * (s[0] + s[1]) ||
	    s[0] * s[2] - s[4] * s[4] < -room * room * 1e3 - room * (s[0] + s[2]) ||
	    s[1] * s[2] - s[5] * s[5] < -room * room * 1e3 - room * (s[1] + s[2]))
		return FALSE;
	return s[0] * (s[1] * s[2] - s[5] * s[5]) - s[3] * (s[3] * s[2] - s[5] * s[4]) + s[4] * (s[3] * s[5] - s[1] * s[4]) >=
	       -10.0 * room * (t[0] + t[1] + t[2]) * (t[0] + t[1] + t[2]);
}

/* ==========================================================================
 * From shapes
 * ========================================================================== */

static gboolean
from_solid (LrgMass           *self,
            const WeightSolid *solid,
            gdouble            density,
            gdouble            wall)
{
	Moments m;

	if (solid == NULL || !isfinite (density) || density <= 0.0 || isnan (wall) || wall < 0.0)
		return FALSE;
	_lrg_weight_solid_between (solid, 0.0, wall > 0.0 ? wall : INFINITY, &m);
	if (!(m.m > 0.0))
		return FALSE;
	_lrg_moments_to_mass (&m, self);
	lrg_mass_scale (self, density);
	return TRUE;
}

gboolean
lrg_mass_init_shape (LrgMass         *self,
                     LrgPhysicsShape *shape,
                     gdouble          density,
                     gdouble          wall)
{
	WeightSolid *solid;
	gboolean     good;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), FALSE);
	memset (self, 0, sizeof *self);
	solid = _lrg_weight_solid_new_shape (shape);
	good = from_solid (self, solid, density, wall);
	_lrg_weight_solid_free (solid);
	return good;
}

gboolean
lrg_mass_init_mesh (LrgMass      *self,
                    const gfloat *positions,
                    guint         n_floats,
                    const guint  *indices,
                    guint         n_indices,
                    gdouble       density,
                    gdouble       wall,
                    LrgMassMesh  *out_mesh)
{
	WeightSolid *solid;
	gboolean     good;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (positions != NULL || n_floats == 0, FALSE);
	memset (self, 0, sizeof *self);
	solid = _lrg_weight_solid_new_mesh (positions, n_floats / 3u, indices, n_indices);
	if (out_mesh != NULL)
		*out_mesh = solid != NULL ? _lrg_weight_solid_get_mesh (solid) : LRG_MASS_MESH_FLAT;
	good = from_solid (self, solid, density, wall);
	_lrg_weight_solid_free (solid);
	return good;
}
