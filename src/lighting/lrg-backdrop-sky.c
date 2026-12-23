/* lrg-backdrop-sky.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The sky of LrgBackdrop.
 *
 * Air: single scattering in an atmosphere of molecules (Rayleigh), haze
 * (Mie) and ozone, with the coefficients of Bruneton and Neyret and of
 * Hillaire (2020).  Light scattered more than once is an even glow that
 * follows the sunlight reaching the same height; without it the sky after
 * sunset is far too dark.  It is worked out once into a small table over
 * the elevation and the angle to the sun's heading, which leaves only the
 * phase functions for each pixel.
 *
 * Clouds: a layer 900 m thick on a round earth, marched through a noise
 * density with a few steps towards the sun for its own shadow, and a thin
 * sheet of cirrus above.  An overcast sky is the CIE distribution with
 * some structure.
 */

#include "config.h"

#include "lrg-backdrop-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../shading/lrg-noise.h"
#include "../shading/lrg-parallel-rows-private.h"

/* metres */
#define EARTH_RADIUS (6360000.0f)
#define AIR_TOP      (6460000.0f)
#define RAYLEIGH_H   (8000.0f)
#define MIE_H        (1200.0f)
#define CLOUD_BASE   (1400.0f)
#define CLOUD_TOP    (2500.0f)
#define CIRRUS_H     (8000.0f)
#define MIE_G        (0.76f)

/* scattering per metre at the ground */
static const LrgBdVec rayleigh = { 5.802e-6f, 13.558e-6f, 33.1e-6f };
static const LrgBdVec ozone = { 0.650e-6f, 1.881e-6f, 0.085e-6f };

/* sunlight above the air, as the radiance of a white surface facing it;
 * about 1 is left of it on the ground at noon */
static const LrgBdVec sun_above = { 1.18f, 1.18f, 1.18f };

static gfloat
mie_scattering (const LrgBdSky *sky)
{
	return 2.0e-6f + 26.0e-6f * sky->haze * sky->haze;
}

static LrgBdVec
exp_vec (LrgBdVec tau)
{
	return bd_vec (expf (-tau.x), expf (-tau.y), expf (-tau.z));
}

/* distance from height @r (measured from the centre) to the sphere of
 * radius @radius; negative when it is missed */
static gfloat
sphere_exit (gfloat r,
             gfloat mu,
             gfloat radius)
{
	gdouble b = (gdouble) r * mu;
	gdouble disc = b * b - (gdouble) r * r + (gdouble) radius * radius;

	return disc < 0.0 ? -1.0f : (gfloat) (-b + sqrt (disc));
}

/* the near crossing, for a ray from outside */
static gfloat
sphere_entry (gfloat r,
              gfloat mu,
              gfloat radius)
{
	gdouble b = (gdouble) r * mu;
	gdouble disc = b * b - (gdouble) r * r + (gdouble) radius * radius;

	return disc < 0.0 ? -1.0f : (gfloat) (-b - sqrt (disc));
}

static LrgBdVec
extinction (const LrgBdSky *sky,
            gfloat          height)
{
	gfloat h = MAX (height, 0.0f);
	gfloat m = 1.1f * mie_scattering (sky) * expf (-h / MIE_H);
	LrgBdVec e = bd_mul (rayleigh, expf (-h / RAYLEIGH_H));

	e = bd_mad (e, ozone, MAX (0.0f, 1.0f - fabsf (h - 25000.0f) / 15000.0f));
	return bd_vec (e.x + m, e.y + m, e.z + m);
}

/* what is left of the sunlight at a height, the sun @mu high */
static LrgBdVec
sun_transmittance (const LrgBdSky *sky,
                   gfloat          height,
                   gfloat          mu)
{
	const guint steps = 24;
	gfloat r = EARTH_RADIUS + MAX (height, 0.0f);
	gfloat len;
	LrgBdVec tau = { 0.0f, 0.0f, 0.0f };
	guint i;

	/* the earth is in the way; the edge is softened by the sun's disc */
	if (mu < 0.0f && sphere_entry (r, mu, EARTH_RADIUS - 200.0f) > 0.0f)
		return bd_vec (0.0f, 0.0f, 0.0f);
	len = sphere_exit (r, mu, AIR_TOP);
	for (i = 0; i < steps; i++)
	{
		/* steps grow with the distance: the thick air is near */
		gfloat a = (gfloat) i / steps;
		gfloat b = (i + 1.0f) / steps;
		gfloat t0 = len * a * a;
		gfloat t1 = len * b * b;
		gfloat t = 0.5f * (t0 + t1);
		gfloat h = sqrtf (r * r + t * t + 2.0f * r * t * mu) - EARTH_RADIUS;

		tau = bd_mad (tau, extinction (sky, h), t1 - t0);
	}
	return exp_vec (tau);
}

/* the elevation of a table row: fine at the horizon */
static gfloat
row_elevation (gfloat row)
{
	gfloat s = 2.0f * row / (LRG_BD_SKY_ROWS - 1) - 1.0f;

	return 0.5f * LRG_BD_PI * s * fabsf (s);
}

static void
scatter (const LrgBdSky *sky,
         LrgBdVec        dir,
         LrgBdVec       *out_air,
         LrgBdVec       *out_mie)
{
	const guint steps = 32;
	const gfloat r0 = EARTH_RADIUS + 200.0f;
	const gfloat mie0 = mie_scattering (sky);
	gfloat ground = dir.y < 0.0f ? sphere_entry (r0, dir.y, EARTH_RADIUS) : -1.0f;
	gfloat len = ground > 0.0f ? ground : sphere_exit (r0, dir.y, AIR_TOP);
	LrgBdVec tau = { 0.0f, 0.0f, 0.0f };
	LrgBdVec air = { 0.0f, 0.0f, 0.0f };
	LrgBdVec mie = { 0.0f, 0.0f, 0.0f };
	guint i;

	for (i = 0; i < steps; i++)
	{
		gfloat a = (gfloat) i / steps;
		gfloat b = (i + 1.0f) / steps;
		gfloat t0 = len * a * a;
		gfloat t1 = len * b * b;
		gfloat t = 0.5f * (t0 + t1);
		LrgBdVec p = bd_vec (dir.x * t, r0 + dir.y * t, dir.z * t);
		gfloat r = sqrtf (bd_dot (p, p));
		gfloat h = r - EARTH_RADIUS;
		gfloat mu = bd_dot (p, sky->sun) / r;
		LrgBdVec ext = extinction (sky, h);
		LrgBdVec here;
		LrgBdVec light = bd_had (sun_above, sun_transmittance (sky, h, mu));
		/* scattered light arrives from everywhere the sun still reaches */
		LrgBdVec glow = bd_had (sun_above, sun_transmittance (sky, h + 3000.0f, 0.75f * mu + 0.13f));
		LrgBdVec through;
		LrgBdVec ray = bd_mul (rayleigh, expf (-MAX (h, 0.0f) / RAYLEIGH_H));
		gfloat m = mie0 * expf (-MAX (h, 0.0f) / MIE_H);

		here = exp_vec (bd_mad (tau, ext, 0.5f * (t1 - t0)));
		tau = bd_mad (tau, ext, t1 - t0);
		through = bd_mul (here, t1 - t0);
		glow = bd_mul (glow, 0.3f * bd_smooth (-0.22f, 0.15f, mu));
		/* the phase functions are normalised to an average of 1 over the
		 * sphere here; the radiance of a white surface is E / pi, so the
		 * scattered radiance E / (4 pi) is a quarter of it */
		air = bd_add (air, bd_had (through, bd_had (ray, bd_mul (light, 0.25f))));
		mie = bd_add (mie, bd_had (through, bd_mul (light, 0.25f * m)));
		/* multiple scattering goes with the haze-free part: even light */
		air = bd_add (air, bd_had (through, bd_had (bd_vec (ray.x + m, ray.y + m, ray.z + m),
		                                            bd_mul (glow, 1.0f))));
	}
	*out_air = air;
	*out_mie = mie;
}

LrgBdVec
_lrg_bd_sky_air (const LrgBdSky *sky,
                 LrgBdVec        dir)
{
	gfloat flat = sqrtf (dir.x * dir.x + dir.z * dir.z);
	gfloat sun_flat = sqrtf (sky->sun.x * sky->sun.x + sky->sun.z * sky->sun.z);
	gfloat cs = flat > 1e-6f && sun_flat > 1e-6f ?
	            (dir.x * sky->sun.x + dir.z * sky->sun.z) / (flat * sun_flat) : 1.0f;
	gfloat el = asinf (bd_clamp (dir.y, -1.0f, 1.0f)) / (0.5f * LRG_BD_PI);
	gfloat row = (0.5f + 0.5f * (el < 0.0f ? -sqrtf (-el) : sqrtf (el))) * (LRG_BD_SKY_ROWS - 1);
	gfloat col = acosf (bd_clamp (cs, -1.0f, 1.0f)) / LRG_BD_PI * (LRG_BD_SKY_COLUMNS - 1);
	guint r = MIN ((guint) row, LRG_BD_SKY_ROWS - 2);
	guint c = MIN ((guint) col, LRG_BD_SKY_COLUMNS - 2);
	gfloat fr = row - r;
	gfloat fc = col - c;
	gfloat mu = bd_dot (dir, sky->sun);
	gfloat g = MIE_G;
	gfloat k;
	gfloat phase_r;
	gfloat phase_m;
	LrgBdVec air;
	LrgBdVec mie;
	LrgBdVec night = { 0.00010f, 0.00016f, 0.00032f };

	air = bd_mix (bd_mix (sky->air[r][c], sky->air[r][c + 1], fc),
	              bd_mix (sky->air[r + 1][c], sky->air[r + 1][c + 1], fc), fr);
	mie = bd_mix (bd_mix (sky->mie[r][c], sky->mie[r][c + 1], fc),
	              bd_mix (sky->mie[r + 1][c], sky->mie[r + 1][c + 1], fc), fr);
	/* the table's air holds the even light too; its share in the swing of
	 * the Rayleigh phase is small */
	phase_r = 0.75f * (1.0f + mu * mu);
	k = 1.0f + g * g - 2.0f * g * mu;
	phase_m = 1.5f * (1.0f - g * g) * (1.0f + mu * mu) / ((2.0f + g * g) * k * sqrtf (k));
	air = bd_mad (bd_mul (air, 0.35f + 0.65f * phase_r), mie, phase_m);
	/* airglow and distant lights: never quite black */
	return bd_mad (air, night, 1.0f + 2.0f * expf (-6.0f * MAX (dir.y, 0.0f)));
}

/* ==========================================================================
 * Clouds
 * ========================================================================== */

/* density 0 .. 1 at a point given in metres, the ground at y = 0; @cover is
 * the share of the sky under cloud there */
static gfloat
cloud_density (const LrgBdSky *sky,
               LrgBdVec        p,
               gfloat          height,
               gfloat          cover,
               gint            octaves,
               gfloat          footprint)
{
	gfloat h = (height - CLOUD_BASE) / (CLOUD_TOP - CLOUD_BASE);
	gfloat n;
	gfloat shape;
	const gfloat s = 1.0f / 2100.0f;

	if (h <= 0.0f || h >= 1.0f)
		return 0.0f;
	/* flat below, round on top */
	shape = bd_smooth (0.0f, 0.12f, h) * (1.0f - h * h);
	n = 0.5f + 0.78f * lrg_noise_fbm3 (p.x * s, height * s * 1.3f, p.z * s, octaves, 2.1f, 0.5f,
	                                   footprint * s, sky->seed ^ 0xc10dU);
	return bd_clamp ((n * (0.55f + 0.45f * shape) - (0.98f - 0.76f * cover)) * 5.5f, 0.0f, 1.0f) *
	       bd_smooth (0.0f, 0.1f, shape);
}

/* two lobes: light bends forward, some comes back */
static gfloat
cloud_phase (gfloat mu)
{
	gfloat g = 0.72f;
	gfloat k = 1.0f + g * g - 2.0f * g * mu;
	gfloat a = (1.0f - g * g) / (k * sqrtf (k));
	gfloat b;

	g = -0.25f;
	k = 1.0f + g * g - 2.0f * g * mu;
	b = (1.0f - g * g) / (k * sqrtf (k));
	/* the peak at the sun would burn everything around it */
	return MIN (0.35f * a + 0.65f * b, 4.0f);
}

static LrgBdLayer
cumulus (const LrgBdSky *sky,
         LrgBdVec        dir,
         gfloat          pixel)
{
	const guint steps = 56;
	const gfloat sigma = 0.011f;
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat t0;
	gfloat t1;
	gfloat through = 1.0f;
	gfloat phase;
	gfloat near_sun;
	gfloat cover;
	gfloat dt;
	gfloat far_fade;
	guint i;
	guint k;

	if (sky->cover <= 0.0f || dir.y < 0.012f)
		return out;
	t0 = sphere_exit (EARTH_RADIUS, dir.y, EARTH_RADIUS + CLOUD_BASE);
	t1 = sphere_exit (EARTH_RADIUS, dir.y, EARTH_RADIUS + CLOUD_TOP);
	far_fade = 1.0f - bd_smooth (18000.0f, 45000.0f, t0);
	if (far_fade <= 0.0f)
		return out;
	t1 = MIN (t1, t0 + 7000.0f);
	dt = (t1 - t0) / steps;
	/* the sun is never behind a heap of cloud: its light would not match */
	near_sun = bd_smooth (0.9998f, 0.998f, bd_dot (dir, sky->sun));
	/* around it the clouds wear thin along their own shapes, so that the
	 * gap is not a round hole */
	cover = sky->cover * bd_smooth (0.999f, 0.95f, bd_dot (dir, sky->sun));
	phase = cloud_phase (bd_dot (dir, sky->sun));
	for (i = 0; i < steps && through > 0.01f; i++)
	{
		gfloat t = t0 + (i + 0.5f) * dt;
		LrgBdVec p = bd_mul (dir, t);
		gfloat height = sqrtf (p.x * p.x + p.z * p.z + (p.y + EARTH_RADIUS) * (p.y + EARTH_RADIUS)) -
		                EARTH_RADIUS;
		gfloat density = near_sun * cloud_density (sky, p, height, cover, 6, t * pixel);
		gfloat depth = 0.0f;
		gfloat lit;
		gfloat step;
		gfloat h;
		LrgBdVec light;

		if (density <= 0.0f)
			continue;
		for (k = 0; k < 4; k++)
		{
			gfloat s = 60.0f * (gfloat) (1u << k);
			LrgBdVec q = bd_mad (p, sky->sun, 0.75f * s);
			gfloat up = height + 0.75f * s * MAX (sky->sun.y, 0.05f);

			depth += (k == 0 ? s : 0.5f * s) * cloud_density (sky, q, up, sky->cover, 3, 0.0f);
		}
		depth *= sigma;
		/* light reaches far into a cloud after many bounces */
		lit = 0.55f * expf (-depth) + 0.3f * expf (-0.28f * depth) + 0.15f * expf (-0.07f * depth);
		h = (height - CLOUD_BASE) / (CLOUD_TOP - CLOUD_BASE);
		light = bd_mul (sky->sun_high, lit * (0.42f + 0.38f * phase));
		light = bd_mad (light, sky->ambient_up, 0.45f + 0.55f * h);
		light = bd_mad (light, sky->ambient_down, 0.5f * (1.0f - h));
		step = expf (-sigma * density * dt);
		out.color = bd_mad (out.color, light, through * (1.0f - step));
		through *= step;
	}
	out.alpha = 1.0f - through;
	if (out.alpha > 0.0f)
	{
		/* the air in front of it */
		gfloat veil = 1.0f - expf (-t0 / (30000.0f - 22000.0f * sky->haze));
		LrgBdVec air = _lrg_bd_sky_air (sky, dir);

		out.color = bd_mix (out.color, bd_mul (air, out.alpha), veil);
		out.color = bd_mul (out.color, far_fade);
		out.alpha *= far_fade;
	}
	return out;
}

static LrgBdLayer
cirrus (const LrgBdSky *sky,
        LrgBdVec        dir,
        gfloat          pixel)
{
	LrgBdLayer out = { { 0.0f, 0.0f, 0.0f }, 0.0f };
	gfloat t;
	gfloat n;
	gfloat patch;
	gfloat f;
	gfloat x;
	gfloat z;
	gfloat bend;
	LrgBdVec light;

	if (sky->cirrus <= 0.0f || dir.y < 0.02f)
		return out;
	t = sphere_exit (EARTH_RADIUS, dir.y, EARTH_RADIUS + CIRRUS_H);
	/* streaks drawn out along the wind, bent by a slower noise */
	x = dir.x * t / 9000.0f;
	z = dir.z * t / 9000.0f;
	f = t * pixel / dir.y / 9000.0f;
	bend = 0.6f * lrg_noise_fbm2 (x * 0.7f, z * 0.7f, 3, 2.0f, 0.5f, f, sky->seed ^ 0x77u);
	n = 0.5f + 0.5f * lrg_noise_fbm2 ((x + 0.35f * z) * 0.55f + bend, (z - 0.35f * x) * 3.2f + bend, 8, 2.0f, 0.58f,
	                                  f * 1.6f, sky->seed ^ 0xc122u);
	patch = 0.5f + 0.5f * lrg_noise_fbm2 (x * 0.45f, z * 0.45f, 3, 2.0f, 0.5f, 0.0f, sky->seed ^ 0x5151u);
	out.alpha = bd_smooth (0.42f, 0.85f, n) * bd_smooth (0.35f, 0.7f, patch) * sky->cirrus *
	            bd_smooth (0.02f, 0.14f, dir.y);
	light = bd_mul (sky->sun_high, 0.32f + 0.22f * cloud_phase (bd_dot (dir, sky->sun)));
	light = bd_mad (light, sky->ambient_up, 0.8f);
	out.color = bd_mul (light, out.alpha);
	return out;
}

static LrgBdVec
overcast (const LrgBdSky *sky,
          LrgBdVec        dir,
          gfloat          pixel)
{
	gfloat y = MAX (dir.y, 0.0f);
	gfloat t = 1.0f / (y + 0.12f);
	gfloat fade = bd_smooth (0.0f, 0.25f, y);
	gfloat f = pixel * t * t;
	gfloat n = lrg_noise_fbm2 (dir.x * t * 1.1f, dir.z * t * 1.1f, 6, 2.0f, 0.5f, f * 1.1f, sky->seed ^ 0x0ca5u);
	gfloat m = lrg_noise_fbm2 (dir.x * t * 0.35f + n * 0.2f, dir.z * t * 0.35f, 3, 2.0f, 0.5f, 0.0f,
	                           sky->seed ^ 0x0ca6u);
	/* CIE overcast: the zenith is three times as bright as the horizon */
	gfloat level = (1.0f + 2.0f * y) / 3.0f * (1.0f + fade * (0.45f * n + 0.4f * m));

	/* a soft lighter patch where the sun would be */
	level *= 1.0f + 0.35f * powf (MAX (bd_dot (dir, sky->sun), 0.0f), 6.0f);
	return bd_mul (sky->overcast_zenith, level);
}

static gfloat
star (const LrgBdSky *sky,
      LrgBdVec        dir,
      gfloat          pixel)
{
	/* one star at most in each cell of a grid on the sphere */
	const gfloat size = 0.02f;
	gfloat el = asinf (bd_clamp (dir.y, -1.0f, 1.0f));
	gint row = (gint) floorf (el / size);
	gfloat around = cosf ((row + 0.5f) * size);
	gint columns = MAX (1, (gint) (2.0f * LRG_BD_PI * MAX (around, 0.0f) / size));
	gfloat az = (atan2f (dir.x, -dir.z) / (2.0f * LRG_BD_PI) + 0.5f) * columns;
	gint col = (gint) floorf (az);
	guint32 h = lrg_hash_2d (sky->seed ^ 0x57a5u, row, col);
	gfloat magnitude = lrg_hash_unit (h);
	gfloat radius = MAX (0.0006f, 0.7f * pixel);
	gfloat dx;
	gfloat dy;
	gfloat d2;

	if (magnitude < 0.55f)
		return 0.0f;
	dx = (az - col - 0.15f - 0.7f * lrg_hash_unit (lrg_hash_mix (h ^ 1u))) * size;
	dy = el - (row + 0.15f + 0.7f * lrg_hash_unit (lrg_hash_mix (h ^ 2u))) * size;
	d2 = (dx * dx + dy * dy) / (radius * radius);
	magnitude = (magnitude - 0.55f) / 0.45f;
	/* the same light on however many pixels */
	return d2 > 9.0f ? 0.0f : expf (-d2) * powf (magnitude, 9.0f) * 0.05f * (0.0006f * 0.0006f) / (radius * radius) * 3.0f;
}

LrgBdVec
_lrg_bd_sky_radiance (const LrgBdSky *sky,
                      LrgBdVec        dir,
                      gfloat          pixel)
{
	LrgBdVec c;
	LrgBdLayer layer;

	if (sky->overcast)
		return overcast (sky, dir, pixel);
	c = _lrg_bd_sky_air (sky, dir);
	if (sky->night > 0.0f && dir.y > 0.0f)
	{
		gfloat s = star (sky, dir, pixel) * sky->stars * sky->night * bd_smooth (0.0f, 0.2f, dir.y);

		c = bd_add (c, bd_vec (s, s, s));
	}
	layer = cirrus (sky, dir, pixel);
	c = bd_mad (layer.color, c, 1.0f - layer.alpha);
	layer = cumulus (sky, dir, pixel);
	c = bd_mad (layer.color, c, 1.0f - layer.alpha);
	return c;
}

/* ==========================================================================
 * Preparation
 * ========================================================================== */

/* the mean radiance a level surface sees above it */
static LrgBdVec
sky_ambient (const LrgBdSky *sky)
{
	const guint rows = 12;
	const guint columns = 24;
	LrgBdVec sum = { 0.0f, 0.0f, 0.0f };
	guint i;
	guint j;

	for (j = 0; j < rows; j++)
	{
		/* even in sin^2: each sample counts the same */
		gfloat y = sqrtf ((j + 0.5f) / rows);
		gfloat flat = sqrtf (1.0f - y * y);

		for (i = 0; i < columns; i++)
		{
			gfloat az = (i + 0.5f) / columns * 2.0f * LRG_BD_PI;

			sum = bd_add (sum, _lrg_bd_sky_radiance (sky, bd_vec (flat * sinf (az), y, -flat * cosf (az)),
			                                         0.05f));
		}
	}
	return bd_mul (sum, 1.0f / (rows * columns));
}

typedef struct
{
	LrgBdSky *sky;
	LrgBdVec  heading;
	LrgBdVec  side;
} AirTable;

static void
air_row (guint    r,
         gpointer user_data)
{
	AirTable *table = (AirTable *) user_data;
	gfloat el = row_elevation ((gfloat) r);
	guint c;

	for (c = 0; c < LRG_BD_SKY_COLUMNS; c++)
	{
		gfloat az = (gfloat) c / (LRG_BD_SKY_COLUMNS - 1) * LRG_BD_PI;
		LrgBdVec dir = bd_mul (table->heading, cosf (az) * cosf (el));

		dir = bd_mad (dir, table->side, sinf (az) * cosf (el));
		dir.y = sinf (el);
		scatter (table->sky, dir, &table->sky->air[r][c], &table->sky->mie[r][c]);
	}
}

void
_lrg_bd_sky_prepare (LrgBdSky *sky)
{
	gfloat flat = sqrtf (MAX (0.0f, 1.0f - sky->sun.y * sky->sun.y));
	const LrgBdVec ground = { 0.14f, 0.13f, 0.09f };
	LrgBdVec level;
	AirTable table;

	/* two level directions: towards the sun and across */
	table.sky = sky;
	table.heading = flat > 1e-5f ? bd_vec (sky->sun.x / flat, 0.0f, sky->sun.z / flat) : bd_vec (0.0f, 0.0f, 1.0f);
	table.side = bd_vec (table.heading.z, 0.0f, -table.heading.x);

	sky->sun_ground = bd_had (sun_above, sun_transmittance (sky, 0.0f, sky->sun.y));
	/* half of the disc is down when its centre is on the horizon */
	sky->sun_ground = bd_mul (sky->sun_ground, bd_smooth (-0.006f, 0.006f, sky->sun.y));
	sky->sun_high = bd_had (sun_above, sun_transmittance (sky, CLOUD_TOP, sky->sun.y));
	sky->night = 1.0f - bd_smooth (-0.2f, -0.06f, sky->sun.y);
	lrg_parallel_rows (LRG_BD_SKY_ROWS, air_row, &table);

	/* first without clouds, which need the ambient light themselves */
	sky->ambient_up = bd_vec (0.0f, 0.0f, 0.0f);
	sky->ambient_down = bd_vec (0.0f, 0.0f, 0.0f);
	{
		gfloat cover = sky->cover;
		gfloat thin = sky->cirrus;
		gboolean closed = sky->overcast;

		sky->cover = 0.0f;
		sky->cirrus = 0.0f;
		sky->overcast = FALSE;
		sky->ambient_up = sky_ambient (sky);
		level = bd_mad (sky->ambient_up, sky->sun_ground, MAX (sky->sun.y, 0.0f));
		sky->ambient_down = bd_had (level, ground);
		sky->cover = cover;
		sky->cirrus = thin;
		sky->overcast = closed;
	}
	if (sky->overcast)
	{
		/* a third of the light comes through, bluish grey, evenly */
		gfloat y = 0.32f * bd_luminance (level) * 9.0f / 7.0f;

		sky->overcast_zenith = bd_vec (0.96f * y, 1.0f * y, 1.07f * y);
		sky->sun_ground = bd_vec (0.0f, 0.0f, 0.0f);
	}
	if (sky->overcast || sky->cover > 0.0f || sky->cirrus > 0.0f)
		sky->ambient_up = sky_ambient (sky);
	level = bd_mad (sky->ambient_up, sky->sun_ground, MAX (sky->sun.y, 0.0f));
	sky->ambient_down = bd_had (level, ground);
}
