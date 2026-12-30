/* lrg-backdrop-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgBackdrop share.  Not installed.
 *
 * lrg-backdrop.c          the object and the two passes over the image
 * lrg-backdrop-sky.c      sun, air, haze, clouds, stars
 * lrg-backdrop-scenery.c  ground, trees, mountains, city, water, studio
 *
 * +Y is up and the eye is at the origin, EYE metres above the ground.
 * Radiance is linear.  All of it is read-only while the image is made, so
 * any thread may sample any direction.
 */

#pragma once

#include <math.h>
#include <string.h>

#include "lrg-backdrop.h"

G_BEGIN_DECLS

#define LRG_BD_EYE (1.7f)
#define LRG_BD_PI  (3.14159265f)

typedef struct { gfloat x, y, z; } LrgBdVec;

static inline LrgBdVec
bd_vec (gfloat x, gfloat y, gfloat z)
{
	LrgBdVec v;

	v.x = x;
	v.y = y;
	v.z = z;
	return v;
}

static inline LrgBdVec
bd_add (LrgBdVec a, LrgBdVec b)
{
	return bd_vec (a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline LrgBdVec
bd_mul (LrgBdVec a, gfloat s)
{
	return bd_vec (a.x * s, a.y * s, a.z * s);
}

/* a + b s */
static inline LrgBdVec
bd_mad (LrgBdVec a, LrgBdVec b, gfloat s)
{
	return bd_vec (a.x + b.x * s, a.y + b.y * s, a.z + b.z * s);
}

/* component by component */
static inline LrgBdVec
bd_had (LrgBdVec a, LrgBdVec b)
{
	return bd_vec (a.x * b.x, a.y * b.y, a.z * b.z);
}

static inline LrgBdVec
bd_mix (LrgBdVec a, LrgBdVec b, gfloat t)
{
	return bd_vec (a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

static inline gfloat
bd_dot (LrgBdVec a, LrgBdVec b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline LrgBdVec
bd_normalize (LrgBdVec a)
{
	gfloat len = sqrtf (bd_dot (a, a));

	return len > 1e-20f ? bd_mul (a, 1.0f / len) : bd_vec (0.0f, 1.0f, 0.0f);
}

static inline gfloat
bd_clamp (gfloat x, gfloat lo, gfloat hi)
{
	return x < lo ? lo : x > hi ? hi : x;
}

static inline gfloat
bd_smooth (gfloat a, gfloat b, gfloat x)
{
	gfloat t = bd_clamp ((x - a) / (b - a), 0.0f, 1.0f);

	return t * t * (3.0f - 2.0f * t);
}

static inline gfloat
bd_max3 (LrgBdVec a)
{
	return MAX (a.x, MAX (a.y, a.z));
}

static inline gfloat
bd_luminance (LrgBdVec a)
{
	return 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
}

/* the colour of an sRGB hex literal, roughly linear */
static inline LrgBdVec
bd_hex (guint32 rgb)
{
	return bd_vec (powf (((rgb >> 16) & 255) / 255.0f, 2.2f), powf (((rgb >> 8) & 255) / 255.0f, 2.2f),
	               powf ((rgb & 255) / 255.0f, 2.2f));
}

/* a colour and how much of what is behind it is hidden; @color is already
 * weighted with @alpha */
typedef struct
{
	LrgBdVec color;
	gfloat   alpha;
} LrgBdLayer;

/* --- sky ----------------------------------------------------------------- */

#define LRG_BD_SKY_COLUMNS (48)
#define LRG_BD_SKY_ROWS    (128)

typedef struct
{
	LrgBdVec sun;          /* towards it */
	gfloat   haze;
	gfloat   cover;        /* of the heaped clouds */
	gfloat   cirrus;
	gboolean overcast;
	guint32  seed;
	gfloat   exposure;     /* everything but the lamps is multiplied by it */
	gfloat   night;
	gfloat   stars;        /* 0 by day .. 1 */

	LrgBdVec sun_ground;   /* radiance / albedo of a surface facing the sun, no exposure */
	LrgBdVec sun_high;     /* the same at the clouds */
	LrgBdVec ambient_up;   /* mean radiance of the sky, weighted for a level surface */
	LrgBdVec ambient_down; /* light the ground sends back */
	LrgBdVec overcast_zenith;

	/* scattered light by angle to the sun's heading and by elevation:
	 * without a phase (Rayleigh and multiple) and Mie */
	LrgBdVec air[LRG_BD_SKY_ROWS][LRG_BD_SKY_COLUMNS];
	LrgBdVec mie[LRG_BD_SKY_ROWS][LRG_BD_SKY_COLUMNS];
} LrgBdSky;

/* fills everything from sun, haze, cover, cirrus, overcast and seed */
void     _lrg_bd_sky_prepare  (LrgBdSky       *sky);
/* the air alone, without exposure */
LrgBdVec _lrg_bd_sky_air      (const LrgBdSky *sky,
                               LrgBdVec        dir);
/* air, clouds and stars; no sun disc, no exposure.  @pixel is the angle of
 * a pixel in radians */
LrgBdVec _lrg_bd_sky_radiance (const LrgBdSky *sky,
                               LrgBdVec        dir,
                               gfloat          pixel);

/* --- scenery ------------------------------------------------------------- */

typedef struct _LrgBdScene LrgBdScene;

/* what the direction shows beyond the scenery: the finished sky */
typedef LrgBdVec (*LrgBdSkyFunc) (LrgBdVec dir,
                                  gpointer user_data);

/* snow on the ground and on trees, 0 to 1; 0 is the picture without it to the bit */
G_GNUC_INTERNAL void _lrg_bd_scene_set_snow (LrgBdScene *scene,
                                             gfloat      snow);

LrgBdScene * _lrg_bd_scene_new    (LrgBackdropScenery  scenery,
                                   gboolean            foreground,
                                   const LrgBdSky     *sky,
                                   LrgBdSkyFunc        behind,
                                   gpointer            user_data);
void         _lrg_bd_scene_free   (LrgBdScene         *scene);
/* the scenery in front of the sky; no exposure */
LrgBdLayer   _lrg_bd_scene_sample (const LrgBdScene   *scene,
                                   LrgBdVec            dir,
                                   gfloat              pixel);

/* the studio stands alone */
LrgBdVec     _lrg_bd_studio_key    (gfloat   heading,
                                    guint32  seed);
LrgBdVec     _lrg_bd_studio_sample (LrgBdVec dir,
                                    gfloat   heading,
                                    guint32  seed,
                                    gfloat   pixel);

/* The picture a `.backdrop.yaml` stands for, from the asset cache when it was
 * painted before.  Any thread may call this. */
LrgHdrImage * _lrg_backdrop_load_image (const gchar  *path,
                                        GError      **error);

G_END_DECLS
