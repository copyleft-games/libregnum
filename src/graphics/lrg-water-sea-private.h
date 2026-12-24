/* lrg-water-sea-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How #LrgWaterSurface draws open water: as far as one can see around the
 * camera, from above and from below, with what an ocean knows of the water near
 * the player.  Private.
 */

#pragma once

#include <glib.h>
#include <raylib.h>

#include "lrg-water-surface.h"
#include "lrg-light-set.h"

G_BEGIN_DECLS

#define WATER_SEA_WAVES (128)

/* A square of numbers that lies on the water: rows along x, the world's place of
 * the middle of its first cell.  @serial tells when they have changed. */
typedef struct
{
	const gfloat *data;
	guint         n;
	gfloat        cell;
	gdouble       corner[2];
	guint         serial;
} WaterSeaMap;

/* What is drawn; the numbers are read when it is handed over. */
typedef struct
{
	guint       n_waves;
	gfloat      a[WATER_SEA_WAVES * 4];      /* direction, amplitude, wave number */
	gfloat      b[WATER_SEA_WAVES * 4];      /* phase at @origin, pull, the
	                                          * slope variance from this one on; the
	                                          * longest come first */
	gdouble     origin[2];                   /* the world's place phases are at */
	gfloat      level;
	gfloat      lift;
	gfloat      significant;                 /* m */
	gfloat      breaks;                      /* the fold where it is white */
	gfloat      wind;                        /* m/s */
	gfloat      ripples;                     /* slope of what is too small for the waves */
	WaterSeaMap near;                        /* one number: raised by; places at rest */
	WaterSeaMap foam;                        /* one: 0 to 1; places at rest */
	WaterSeaMap surf;                        /* four: height, depth, share, breaking */
	WaterSeaMap ground;                      /* one: height; everywhere the corner's when n is 0 */
	gboolean    has_ground;
	guint       n_hulls;                     /* 8 at most */
	gfloat      hulls[8 * 4];                /* middle from @origin, half length, half width */
	gfloat      hull_way[8 * 4];             /* cosine and sine of its heading */
	gfloat      absorb[3];                   /* 1/m: red, green, blue */
	gfloat      scatter[3];                  /* 1/m */
	gfloat      refraction;
	gfloat      radius;                      /* m to the farthest ring */
	gfloat      cell;                        /* m, of the finest ring */
	gfloat      caustics;                    /* 0 to 1 */
	gfloat      lens;                        /* drops on the lens, 0 to 1 */
	gdouble     time;
} WaterSeaInput;

/* What the surface itself knows. */
typedef struct
{
	const gfloat *foam_color;
	const gfloat *horizon;
	const gfloat *zenith;
	const gfloat *sun_dir;
	const gfloat *sun_color;
	const gfloat *optics;
	gfloat        env_reflection;
	gfloat        roughness;
	gboolean      marched;
	Texture2D     scene;                     /* id 0: none */
	gint          scene_mips;
	Texture2D     depth;                     /* id 0: none */
	LrgEnvironment *environment;
	LrgLightSet  *lights;
	Texture2D     ripples;
} WaterSeaLook;

typedef struct _WaterSea WaterSea;

G_GNUC_INTERNAL WaterSea * _lrg_water_sea_new         (void);
G_GNUC_INTERNAL void       _lrg_water_sea_free        (WaterSea            *self);
G_GNUC_INTERNAL void       _lrg_water_sea_release_gpu (WaterSea            *self);
G_GNUC_INTERNAL void       _lrg_water_sea_set         (WaterSea            *self,
                                                       const WaterSeaInput *input);
/* What stands under water, before the surface goes over it: light that fades,
 * murk and caustics.  Only where the camera is in the water. */
G_GNUC_INTERNAL gboolean   _lrg_water_sea_draw_below  (WaterSea            *self,
                                                       const WaterSeaLook  *look,
                                                       const gfloat        *eye);
G_GNUC_INTERNAL gboolean   _lrg_water_sea_draw        (WaterSea            *self,
                                                       const WaterSeaLook  *look,
                                                       const gfloat        *eye);
G_GNUC_INTERNAL gboolean   _lrg_water_sea_draw_depth  (WaterSea            *self,
                                                       const gfloat        *eye);
/* Drops on the lens, over everything. */
G_GNUC_INTERNAL gboolean   _lrg_water_sea_draw_lens   (WaterSea            *self,
                                                       const WaterSeaLook  *look);
/* The caustic picture, for tests: its mean and its largest number at a depth
 * (0 to 3). */
G_GNUC_INTERNAL gboolean   _lrg_water_sea_read_caustics (WaterSea          *self,
                                                       const WaterSeaLook  *look,
                                                       guint                slice,
                                                       gfloat              *out_mean,
                                                       gfloat              *out_most);

/* Of the surface (lrg-water-surface.c). */
G_GNUC_INTERNAL void       _lrg_water_surface_set_sea (LrgWaterSurface     *surface,
                                                       const WaterSeaInput *input);
G_GNUC_INTERNAL gboolean   _lrg_water_surface_draw_below (LrgWaterSurface  *surface,
                                                       const gfloat        *eye);
G_GNUC_INTERNAL gboolean   _lrg_water_surface_draw_lens (LrgWaterSurface   *surface);
G_GNUC_INTERNAL gboolean   _lrg_water_surface_read_caustics (LrgWaterSurface *surface,
                                                       guint                slice,
                                                       gfloat              *out_mean,
                                                       gfloat              *out_most);

G_END_DECLS
