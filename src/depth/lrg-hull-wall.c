/* lrg-hull-wall.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullWall.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-hull-wall-private.h"

G_DEFINE_BOXED_TYPE (LrgHullMaterial, lrg_hull_material, lrg_hull_material_copy, lrg_hull_material_free)
G_DEFINE_BOXED_TYPE (LrgHullWall, lrg_hull_wall, lrg_hull_wall_copy, lrg_hull_wall_free)
G_DEFINE_BOXED_TYPE (LrgHullStrength, lrg_hull_strength, lrg_hull_strength_copy, lrg_hull_strength_free)

GType
lrg_hull_shape_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HULL_PLATE, "LRG_HULL_PLATE", "plate" },
			{ LRG_HULL_DISC, "LRG_HULL_DISC", "disc" },
			{ LRG_HULL_CYLINDER, "LRG_HULL_CYLINDER", "cylinder" },
			{ LRG_HULL_SPHERE, "LRG_HULL_SPHERE", "sphere" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHullShape", values));
	}
	return type;
}

LrgHullMaterial *
lrg_hull_material_copy (const LrgHullMaterial *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_material_free (LrgHullMaterial *self)
{
	g_free (self);
}

LrgHullWall *
lrg_hull_wall_copy (const LrgHullWall *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_wall_free (LrgHullWall *self)
{
	g_free (self);
}

LrgHullStrength *
lrg_hull_strength_copy (const LrgHullStrength *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_hull_strength_free (LrgHullStrength *self)
{
	g_free (self);
}

/* Handbook values.  How far a welded wall stretches before a seam tears, and the
 * damping of a wall with all that hangs on it, are estimates. */
static const LrgHullMaterial materials[] = {
	{ 7850.0, 206e9, 0.30, 250e6, 400e6, 0.05, 0.010 },
	{ 7850.0, 206e9, 0.30, 355e6, 490e6, 0.05, 0.010 },
	{ 7850.0, 206e9, 0.30, 550e6, 690e6, 0.04, 0.010 },
	{ 7850.0, 206e9, 0.30, 690e6, 790e6, 0.035, 0.010 },
	{ 4430.0, 114e9, 0.34, 828e6, 895e6, 0.03, 0.008 },
	{ 2660.0, 71e9, 0.33, 215e6, 305e6, 0.03, 0.010 },
	{ 1190.0, 3.1e9, 0.37, 70e6, 70e6, 0.0, 0.060 },
	{ 2500.0, 72e9, 0.22, 45e6, 45e6, 0.0, 0.008 },
	{ 1800.0, 18e9, 0.30, 200e6, 200e6, 0.0, 0.030 },
	{ 700.0, 11e9, 0.35, 50e6, 50e6, 0.0, 0.030 }
};

static const gchar *const material_names[] = {
	"mild-steel", "high-tensile-steel", "hy-80", "hy-100", "titanium", "aluminium", "acrylic", "glass", "grp", "oak", NULL
};

gboolean
lrg_hull_material_init_preset (LrgHullMaterial *self,
                               const gchar     *name)
{
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);
	*self = materials[0];
	if (name == NULL)
		return TRUE;
	for (i = 0; material_names[i] != NULL; i++)
		if (strcmp (name, material_names[i]) == 0)
		{
			*self = materials[i];
			return TRUE;
		}
	return FALSE;
}

const gchar * const *
lrg_hull_material_list_presets (void)
{
	return material_names;
}

void
lrg_hull_wall_init (LrgHullWall  *self,
                    LrgHullShape  shape,
                    gdouble       size,
                    gdouble       thickness,
                    const gchar  *material)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->shape = shape;
	self->width = shape == LRG_HULL_CYLINDER ? 4.0 * size : size;
	self->height = size;
	self->radius = size;
	self->thickness = thickness;
	self->clamped = TRUE;
	self->quality = 1.0;
	if (!lrg_hull_material_init_preset (&self->material, material))
		g_warning ("LrgHullWall: there is no material \"%s\"; it is mild steel now", material);
}

static gboolean
is_size (gdouble value)
{
	return value >= 1e-6 && value <= 1e6;
}

gboolean
_lrg_hull_wall_is_right (const LrgHullWall *self)
{
	const LrgHullMaterial *m = &self->material;
	const gboolean         round = self->shape != LRG_HULL_PLATE;

	return is_size (self->thickness) && (!round || is_size (self->radius))
	       && (self->shape == LRG_HULL_DISC || self->shape == LRG_HULL_SPHERE || is_size (self->width))
	       && (round || is_size (self->height)) && self->quality > 0.0 && self->quality <= 10.0
	       && m->density > 0.0 && m->density < 1e6 && m->modulus > 0.0 && m->modulus < 1e15 && m->poisson >= 0.0 && m->poisson < 0.5
	       && m->yield > 0.0 && m->ultimate >= m->yield && m->ultimate < 1e15 && m->stretch >= 0.0 && m->stretch < 10.0
	       && isfinite (self->spacing) && isfinite (self->rib_height) && isfinite (self->rib_thickness);
}

void
_lrg_hull_wall_get_bay (const LrgHullWall *self,
                        gdouble           *out_long,
                        gdouble           *out_short)
{
	gdouble a = self->shape == LRG_HULL_PLATE ? MAX (self->width, self->height) : self->width;
	gdouble b = self->shape == LRG_HULL_PLATE ? MIN (self->width, self->height) : self->radius;

	switch (self->shape)
	{
	case LRG_HULL_DISC:
		/* the square with the same area */
		a = b = sqrt (G_PI) * self->radius;
		break;
	case LRG_HULL_CYLINDER:
		/* half of the way round, and from frame to frame */
		b = self->spacing > 0.0 ? MIN (self->spacing, self->width) : self->width;
		a = G_PI * self->radius;
		break;
	case LRG_HULL_SPHERE:
		a = b = self->radius;
		break;
	default:
		if (self->spacing > 0.0 && self->spacing < a)
			a = self->spacing;
		break;
	}
	*out_long = MAX (a, b);
	*out_short = MIN (a, b);
}

/* Value of a table over the ratio of the sides, 1 to infinity, which it has at
 * 1 / ratio. */
static gdouble
by_ratio (const gdouble *table,
          gdouble        ratio)
{
	static const gdouble at[] = { 1.0, 1.2, 1.4, 1.6, 1.8, 2.0 };
	guint                i;

	for (i = 0; i + 1u < G_N_ELEMENTS (at); i++)
		if (ratio <= at[i + 1u])
			return table[i] + (ratio - at[i]) / (at[i + 1u] - at[i]) * (table[i + 1u] - table[i]);
	/* on to that of a strip */
	return table[6] + (table[5] - table[6]) * pow (2.0 / ratio, 4.0);
}

/* Timoshenko and Woinowsky-Krieger, tables 8 and 35, Poisson's ratio 0.3: the
 * largest stress over q b^2 / t^2, and the way of the middle over q b^4 / E t^3 */
static const gdouble stress_clamped[7] = { 0.3078, 0.3834, 0.4356, 0.4680, 0.4872, 0.4974, 0.5000 };
static const gdouble stress_lying[7] = { 0.2874, 0.3762, 0.4530, 0.5172, 0.5688, 0.6102, 0.7500 };
static const gdouble way_clamped[7] = { 0.0138, 0.0188, 0.0226, 0.0251, 0.0267, 0.0277, 0.0284 };
static const gdouble way_lying[7] = { 0.0444, 0.0616, 0.0770, 0.0906, 0.1017, 0.1110, 0.1421 };

/* Bending of a flat wall: stress in pascal for each pascal on it. */
static gdouble
flat_stress (const LrgHullWall *self,
             gdouble            a,
             gdouble            b)
{
	const gdouble t2 = self->thickness * self->thickness;

	if (self->shape == LRG_HULL_DISC)
		return (self->clamped ? 0.75 : 0.375 * (3.0 + self->material.poisson)) * self->radius * self->radius / t2;
	return by_ratio (self->clamped ? stress_clamped : stress_lying, a / b) * b * b / t2;
}

/* A flat wall that bulges hangs in its edges like a skin: a strip that has gone
 * w is longer by 8/3 (w / b)^2 and carries 8 N w / b^2, along each side. */
static gdouble
skin_strength (const LrgHullMaterial *m,
               gdouble                t,
               gdouble                a,
               gdouble                b)
{
	return 8.0 * m->ultimate * t * b * sqrt (0.375 * m->stretch) * (1.0 / (a * a) + 1.0 / (b * b));
}

static void
flat_strength (const LrgHullWall *self,
               LrgHullStrength   *out)
{
	const LrgHullMaterial *m = &self->material;
	const gdouble          t = self->thickness;
	gdouble                a;
	gdouble                b;

	_lrg_hull_wall_get_bay (self, &a, &b);
	out->yield = m->yield / flat_stress (self, a, b);
	out->collapse = out->yield;
	out->opening = self->shape == LRG_HULL_DISC ? G_PI * self->radius * self->radius : a * b;
	if (m->stretch > 0.0)
	{
		out->collapse = MAX (1.5 * out->yield, skin_strength (m, t, a, b));
	}
	if (self->shape == LRG_HULL_PLATE && self->spacing > 0.0 && self->spacing < MAX (self->width, self->height)
	    && self->rib_height > 0.0 && self->rib_thickness > 0.0)
	{
		/* a rib with the skin it takes along, held at both ends */
		const gdouble span = MIN (self->width, self->height);
		const gdouble skin = MIN (self->spacing, 40.0 * t);
		const gdouble rib = self->rib_height * self->rib_thickness;
		const gdouble middle = 0.5 * rib * (self->rib_height + t) / (rib + skin * t);
		const gdouble inertia = self->rib_thickness * pow (self->rib_height, 3.0) / 12.0
		                        + rib * pow (0.5 * (self->rib_height + t) - middle, 2.0)
		                        + skin * pow (t, 3.0) / 12.0 + skin * t * middle * middle;
		const gdouble far = 0.5 * t + self->rib_height - middle;
		gdouble       all;

		out->overall = 12.0 * m->yield * inertia / (far * self->spacing * span * span);
		/* One and a half times that to go through as a hinge.  Then the skin of
		 * all of it hangs in its edges. */
		all = MAX (1.5 * out->overall, m->stretch > 0.0 ? skin_strength (m, t, MAX (self->width, self->height), span) : 0.0);
		if (all < out->collapse)
		{
			out->collapse = all;
			out->opening = self->width * self->height;
		}
		out->yield = MIN (out->yield, out->overall);
	}
	out->collapse *= self->quality;
	out->burst = out->collapse;
}

/* The lower curve of BS 5500 through some 700 tests of cylinders, collapse over
 * yield at steps of a quarter of buckling over yield. */
static gdouble
collapse_curve (gdouble ratio)
{
	static const gdouble curve[] = {
		0.0, 0.1245, 0.2505, 0.3750, 0.4995, 0.6045, 0.6795, 0.7200, 0.7545, 0.7800, 0.8025, 0.8220, 0.8355,
		0.8490, 0.8610, 0.8700, 0.8790, 0.8865, 0.8955, 0.9045, 0.9135, 0.9165, 0.9240, 0.9285, 0.9345, 0.9405,
		0.9465, 0.9525, 0.9585
	};
	const gdouble at = 4.0 * ratio;
	const guint   i = (guint) CLAMP (at, 0.0, G_N_ELEMENTS (curve) - 2.0);

	if (at >= G_N_ELEMENTS (curve) - 1.0)
		return 1.0 - (1.0 - curve[G_N_ELEMENTS (curve) - 1u]) * 7.0 / ratio;
	return curve[i] + (at - i) * (curve[i + 1u] - curve[i]);
}

static void
cylinder_strength (const LrgHullWall *self,
                   LrgHullStrength   *out)
{
	const LrgHullMaterial *m = &self->material;
	const gdouble          r = self->radius;
	const gdouble          t = self->thickness;
	const gdouble          nu = m->poisson;
	const gboolean         framed = self->spacing > 0.0 && self->spacing < self->width && self->rib_height > 0.0 && self->rib_thickness > 0.0;
	const gdouble          bay = framed ? self->spacing : self->width;
	const gdouble          wave = G_PI * r / bay;
	gdouble                best = G_MAXDOUBLE;
	gdouble                hoop = 1.0;
	gdouble                n;
	guint                  i;

	/* von Mises 1929, ends that are held round; far out the waves are looked at
	 * in steps, for they may be thousands */
	for (n = 2.0; n < 1e6; n = MAX (n + 1.0, floor (n * 1.01)))
	{
		const gdouble n2 = n * n;
		const gdouble in_skin = 1.0 / pow (n2 / (wave * wave) + 1.0, 2.0);
		const gdouble bending = t * t / (12.0 * r * r * (1.0 - nu * nu)) * pow (n2 - 1.0 + wave * wave, 2.0);
		const gdouble p = m->modulus * t / r / (n2 - 1.0 + 0.5 * wave * wave) * (in_skin + bending);

		if (p < best)
			best = p;
		else if (p > 4.0 * best)
			break;
	}
	out->buckling = best;

	if (framed)
	{
		/* Wilson: what a frame takes off the skin in the middle of the bay */
		const gdouble rib = self->rib_height * self->rib_thickness;
		const gdouble alpha = pow (3.0 * (1.0 - nu * nu), 0.25) / sqrt (r * t);
		const gdouble x = MIN (alpha * bay, 600.0);
		const gdouble below = sinh (x) + sin (x);
		const gdouble big_n = (cosh (x) - cos (x)) / below;
		const gdouble big_g = 2.0 * (sinh (0.5 * x) * cos (0.5 * x) + cosh (0.5 * x) * sin (0.5 * x)) / below;
		const gdouble with = rib + self->rib_thickness * t;
		const gdouble gamma = rib * (1.0 - 0.5 * nu) / (with * (1.0 + 2.0 * big_n * t / (alpha * with)));

		hoop = 1.0 - gamma * big_g;

		/* Bryant 1954, the skin that goes with a frame by Bijlaard */
		best = G_MAXDOUBLE;
		for (i = 2; i <= 16; i++)
		{
			const gdouble n2 = (gdouble) i * i;
			const gdouble slim = t / r;
			const gdouble skin = MIN (bay, 1.556 * sqrt (r * t) / (sqrt (1.0 + 0.5 * n2 * n2 * slim * slim) + n2 * slim / sqrt (3.0)));
			const gdouble apart = 0.5 * (self->rib_height + t);
			const gdouble middle = rib * apart / (rib + skin * t);
			const gdouble inertia = self->rib_thickness * pow (self->rib_height, 3.0) / 12.0 + rib * pow (apart - middle, 2.0)
			                        + skin * pow (t, 3.0) / 12.0 + skin * t * middle * middle;
			const gdouble long_wave = pow (G_PI * r / self->width, 2.0);
			const gdouble p = (n2 - 1.0) * m->modulus * inertia / (r * r * r * bay)
			                  + m->modulus * t / r / ((n2 - 1.0 + 0.5 * long_wave) * pow (n2 / long_wave + 1.0, 2.0));

			best = MIN (best, p);
		}
		out->overall = best;
	}
	/* von Mises' stress of hoop and half as much along */
	out->yield = m->yield * t / (r * sqrt (hoop * hoop - 0.5 * hoop + 0.25));
	best = framed ? MIN (out->buckling, out->overall) : out->buckling;
	out->collapse = MIN (out->yield * collapse_curve (best / out->yield) * self->quality, best);
	out->burst = m->ultimate * t / (r * sqrt (0.75));
	out->opening = framed && out->overall < out->buckling ? r * self->width : r * MIN (bay, 2.0 * r);
}

static void
sphere_strength (const LrgHullWall *self,
                 LrgHullStrength   *out)
{
	const LrgHullMaterial *m = &self->material;
	const gdouble          slim = self->thickness / self->radius;
	const gdouble          outer = self->thickness / (self->radius + 0.5 * self->thickness);
	const gdouble          elastic = 0.7 * 2.0 * m->modulus * outer * outer / sqrt (3.0 * (1.0 - m->poisson * m->poisson)) * self->quality;

	out->buckling = 2.0 * m->modulus * outer * outer / sqrt (3.0 * (1.0 - m->poisson * m->poisson));
	out->yield = 2.0 * m->yield * slim;
	out->collapse = 1.0 / sqrt (1.0 / (elastic * elastic) + 1.0 / (out->yield * out->yield));
	out->burst = 2.0 * m->ultimate * slim;
	out->opening = self->radius * self->radius;
}

gboolean
lrg_hull_wall_get_strength (const LrgHullWall *self,
                            LrgHullStrength   *out)
{
	g_return_val_if_fail (self != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (!_lrg_hull_wall_is_right (self))
		return FALSE;
	switch (self->shape)
	{
	case LRG_HULL_CYLINDER: cylinder_strength (self, out); break;
	case LRG_HULL_SPHERE:   sphere_strength (self, out); break;
	default:                flat_strength (self, out); break;
	}
	return out->collapse > 0.0 && isfinite (out->collapse) && isfinite (out->burst);
}

gdouble
lrg_hull_wall_get_deflection (const LrgHullWall *self,
                              gdouble            pressure)
{
	const LrgHullMaterial *m;
	const gdouble          sign = pressure < 0.0 ? -1.0 : 1.0;
	gdouble                a;
	gdouble                b;
	gdouble                t;
	gdouble                goal;
	gdouble                w;
	guint                  i;

	g_return_val_if_fail (self != NULL, 0.0);
	if (!_lrg_hull_wall_is_right (self) || !isfinite (pressure))
		return 0.0;
	m = &self->material;
	t = self->thickness;
	if (self->shape == LRG_HULL_CYLINDER)
		return pressure * self->radius * self->radius * (1.0 - 0.5 * m->poisson) / (m->modulus * t);
	if (self->shape == LRG_HULL_SPHERE)
		return pressure * self->radius * self->radius * (1.0 - m->poisson) / (2.0 * m->modulus * t);
	_lrg_hull_wall_get_bay (self, &a, &b);
	/* of its own thickness, by bending alone; then w + 0.488 w^3 = goal, where the
	 * skin begins to carry (Timoshenko, article 97, for a disc) */
	if (self->shape == LRG_HULL_DISC)
		goal = (self->clamped ? 3.0 / 16.0 * (1.0 - m->poisson * m->poisson) : 3.0 / 16.0 * (1.0 - m->poisson) * (5.0 + m->poisson))
		       * fabs (pressure) / m->modulus * pow (self->radius / t, 4.0);
	else
		goal = by_ratio (self->clamped ? way_clamped : way_lying, a / b) * fabs (pressure) / m->modulus * pow (b / t, 4.0);
	w = MIN (goal, cbrt (goal / 0.488));
	for (i = 0; i < 8; i++)
		w -= (w + 0.488 * w * w * w - goal) / (1.0 + 1.464 * w * w);
	return sign * w * t;
}

gdouble
lrg_hull_wall_get_frequency (const LrgHullWall *self,
                             guint              m,
                             guint              n,
                             gdouble            water,
                             gdouble            load)
{
	gdouble a;
	gdouble b;
	gdouble g[2];
	gdouble h[2];
	gdouble ratio;
	gdouble bending;
	gdouble mass;
	gdouble k;
	gdouble w2;
	guint   i;

	g_return_val_if_fail (self != NULL && m > 0 && n > 0, 0.0);
	if (!_lrg_hull_wall_is_right (self))
		return 0.0;
	_lrg_hull_wall_get_bay (self, &a, &b);
	for (i = 0; i < 2; i++)
	{
		const guint order = i == 0 ? m : n;

		g[i] = order == 1 ? 1.506 : order + 0.5;
		h[i] = order == 1 ? 1.248 : g[i] * g[i] * (1.0 - 2.0 / (g[i] * G_PI));
	}
	ratio = b / a;
	bending = self->material.modulus * pow (self->thickness, 3.0) / (12.0 * (1.0 - self->material.poisson * self->material.poisson));
	mass = self->material.density * self->thickness;
	k = hypot (g[0] / a, g[1] / b) * G_PI;
	if (water > 0.0 && isfinite (water))
		mass += water / k;
	w2 = pow (G_PI / b, 4.0) * bending / mass
	     * (pow (g[0] * ratio, 4.0) + pow (g[1], 4.0) + 2.0 * ratio * ratio * h[0] * h[1]);
	/* a bent skin has to stretch where it swings: along what of the wave runs
	 * the length of a tube */
	if (self->shape == LRG_HULL_CYLINDER || self->shape == LRG_HULL_SPHERE)
	{
		const gdouble along = self->shape == LRG_HULL_SPHERE ? 1.0 : pow (g[1] / b, 4.0) / pow (hypot (g[0] / a, g[1] / b), 4.0);

		w2 += self->material.modulus * self->thickness / (self->radius * self->radius * mass) * along;
	}
	if (load > 0.0)
		w2 *= 1.0 - MIN (load, 0.97);
	return sqrt (w2) / (2.0 * G_PI);
}

gdouble
_lrg_hull_wall_get_stress (const LrgHullWall *self,
                           gdouble            pressure)
{
	gdouble a;
	gdouble b;

	if (!_lrg_hull_wall_is_right (self))
		return 0.0;
	switch (self->shape)
	{
	case LRG_HULL_CYLINDER: return fabs (pressure) * self->radius / self->thickness;
	case LRG_HULL_SPHERE:   return 0.5 * fabs (pressure) * self->radius / self->thickness;
	default:
		_lrg_hull_wall_get_bay (self, &a, &b);
		return fabs (pressure) * flat_stress (self, a, b);
	}
}

gdouble
lrg_hull_wall_get_cycles (const LrgHullWall *self,
                          gdouble            pressure)
{
	gdouble stress;

	g_return_val_if_fail (self != NULL, 0.0);
	stress = 1e-6 * _lrg_hull_wall_get_stress (self, pressure);
	/* welds of lighter metals take the less the softer they are */
	stress *= 206e9 / MAX (self->material.modulus, 1e6);
	return stress > 0.1 ? pow (10.0, 12.164) / pow (stress, 3.0) : 1e15;
}
