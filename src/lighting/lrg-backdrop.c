/* lrg-backdrop.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBackdrop: the settings, the place and light of the sun, and the two
 * passes over the panorama: first the sky alone, which the second one
 * needs behind the scenery and in windows and water.
 */

#include "config.h"

#include "lrg-backdrop-private.h"
#include "../core/lrg-asset-cache.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-object-yaml-private.h"
#include "../shading/lrg-parallel-rows-private.h"
#include "../world3d/lrg-entity3d.h"

/* goes up when the same settings paint another picture than before */
#define IMAGE_VERSION (1)

#define SUN_RADIUS  (0.00465f)
#define DECLINATION (15.0f)
#define RADIANS(x)  ((x) * LRG_BD_PI / 180.0f)

GType
lrg_backdrop_sky_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_BACKDROP_SKY_CLEAR, "LRG_BACKDROP_SKY_CLEAR", "clear" },
		{ LRG_BACKDROP_SKY_CLOUDY, "LRG_BACKDROP_SKY_CLOUDY", "cloudy" },
		{ LRG_BACKDROP_SKY_OVERCAST, "LRG_BACKDROP_SKY_OVERCAST", "overcast" },
		{ LRG_BACKDROP_SKY_SUNSET, "LRG_BACKDROP_SKY_SUNSET", "sunset" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgBackdropSky"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

GType
lrg_backdrop_scenery_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_BACKDROP_SCENERY_NONE, "LRG_BACKDROP_SCENERY_NONE", "none" },
		{ LRG_BACKDROP_SCENERY_FOREST, "LRG_BACKDROP_SCENERY_FOREST", "forest" },
		{ LRG_BACKDROP_SCENERY_MEADOW, "LRG_BACKDROP_SCENERY_MEADOW", "meadow" },
		{ LRG_BACKDROP_SCENERY_MOUNTAINS, "LRG_BACKDROP_SCENERY_MOUNTAINS", "mountains" },
		{ LRG_BACKDROP_SCENERY_CITY, "LRG_BACKDROP_SCENERY_CITY", "city" },
		{ LRG_BACKDROP_SCENERY_WATERSIDE, "LRG_BACKDROP_SCENERY_WATERSIDE", "waterside" },
		{ LRG_BACKDROP_SCENERY_STUDIO, "LRG_BACKDROP_SCENERY_STUDIO", "studio" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgBackdropScenery"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* everything the sky depends on; compared as bytes */
typedef struct
{
	gint    weather;
	guint   seed;
	gfloat  time_of_day;
	gfloat  latitude;
	gfloat  sun_heading;
	gfloat  cloud_cover;
	gfloat  haze;
	gfloat  stars;
	gfloat  exposure;
	gint    auto_exposure;
} SkyKey;

struct _LrgBackdrop
{
	GObject            parent_instance;

	LrgBackdropSky     sky;
	LrgBackdropScenery scenery;
	guint              seed;
	gfloat             time_of_day;
	gfloat             latitude;
	gfloat             sun_heading;
	gfloat             cloud_cover;
	gfloat             haze;
	gfloat             snow;
	gfloat             stars;
	gfloat             exposure;
	gboolean           auto_exposure;
	gboolean           include_sun;
	guint              samples;
	guint              image_width;
	gboolean           foreground;
	gchar             *light;

	/* the last sky: asking for the direction, colour and light of the sun
	 * and then for the image works it out once */
	GMutex             lock;
	SkyKey             key;
	LrgBdSky          *last;       /* atomic rc box */
};

G_DEFINE_FINAL_TYPE (LrgBackdrop, lrg_backdrop, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SKY,
	PROP_SCENERY,
	PROP_SEED,
	PROP_TIME_OF_DAY,
	PROP_LATITUDE,
	PROP_SUN_HEADING,
	PROP_CLOUD_COVER,
	PROP_HAZE,
	PROP_SNOW,
	PROP_STARS,
	PROP_EXPOSURE,
	PROP_AUTO_EXPOSURE,
	PROP_INCLUDE_SUN,
	PROP_SAMPLES,
	PROP_IMAGE_WIDTH,
	PROP_FOREGROUND,
	PROP_LIGHT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Settings
 * ========================================================================== */

LrgBackdropSky
lrg_backdrop_get_sky (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), LRG_BACKDROP_SKY_CLEAR);

	return self->sky;
}

void
lrg_backdrop_set_sky (LrgBackdrop    *self,
                      LrgBackdropSky  sky)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (sky <= LRG_BACKDROP_SKY_SUNSET);

	if (self->sky == sky)
		return;
	self->sky = sky;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SKY]);
}

LrgBackdropScenery
lrg_backdrop_get_scenery (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), LRG_BACKDROP_SCENERY_NONE);

	return self->scenery;
}

void
lrg_backdrop_set_scenery (LrgBackdrop        *self,
                          LrgBackdropScenery  scenery)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (scenery <= LRG_BACKDROP_SCENERY_STUDIO);

	if (self->scenery == scenery)
		return;
	self->scenery = scenery;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SCENERY]);
}

guint
lrg_backdrop_get_seed (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0);

	return self->seed;
}

void
lrg_backdrop_set_seed (LrgBackdrop *self,
                       guint        seed)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));

	if (self->seed == seed)
		return;
	self->seed = seed;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SEED]);
}

gfloat
lrg_backdrop_get_time_of_day (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->time_of_day;
}

void
lrg_backdrop_set_time_of_day (LrgBackdrop *self,
                              gfloat       hour)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (hour));

	hour = hour < 0.0f ? LRG_BACKDROP_AUTO : hour >= 24.0f ? fmodf (hour, 24.0f) : hour;
	if (self->time_of_day == hour)
		return;
	self->time_of_day = hour;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TIME_OF_DAY]);
}

gfloat
lrg_backdrop_get_latitude (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->latitude;
}

void
lrg_backdrop_set_latitude (LrgBackdrop *self,
                           gfloat       degrees)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (degrees));

	degrees = CLAMP (degrees, -66.0f, 66.0f);
	if (self->latitude == degrees)
		return;
	self->latitude = degrees;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LATITUDE]);
}

gfloat
lrg_backdrop_get_sun_heading (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->sun_heading;
}

void
lrg_backdrop_set_sun_heading (LrgBackdrop *self,
                              gfloat       degrees)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (degrees));

	if (self->sun_heading == degrees)
		return;
	self->sun_heading = degrees;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SUN_HEADING]);
}

gfloat
lrg_backdrop_get_cloud_cover (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->cloud_cover;
}

void
lrg_backdrop_set_cloud_cover (LrgBackdrop *self,
                              gfloat       cover)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (cover));

	cover = cover < 0.0f ? LRG_BACKDROP_AUTO : MIN (cover, 1.0f);
	if (self->cloud_cover == cover)
		return;
	self->cloud_cover = cover;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CLOUD_COVER]);
}

gfloat
lrg_backdrop_get_haze (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->haze;
}

void
lrg_backdrop_set_haze (LrgBackdrop *self,
                       gfloat       haze)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (haze));

	haze = CLAMP (haze, 0.0f, 1.0f);
	if (self->haze == haze)
		return;
	self->haze = haze;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HAZE]);
}

gfloat
lrg_backdrop_get_snow (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->snow;
}

void
lrg_backdrop_set_snow (LrgBackdrop *self,
                       gfloat       snow)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (snow));

	snow = CLAMP (snow, 0.0f, 1.0f);
	if (self->snow == snow)
		return;
	self->snow = snow;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SNOW]);
}

gfloat
lrg_backdrop_get_exposure (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0.0f);

	return self->exposure;
}

void
lrg_backdrop_set_exposure (LrgBackdrop *self,
                           gfloat       ev)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (isfinite (ev));

	ev = CLAMP (ev, -32.0f, 32.0f);
	if (self->exposure == ev)
		return;
	self->exposure = ev;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_EXPOSURE]);
}

gboolean
lrg_backdrop_get_auto_exposure (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), FALSE);

	return self->auto_exposure;
}

void
lrg_backdrop_set_auto_exposure (LrgBackdrop *self,
                                gboolean     auto_exposure)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));

	auto_exposure = !!auto_exposure;
	if (self->auto_exposure == auto_exposure)
		return;
	self->auto_exposure = auto_exposure;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_AUTO_EXPOSURE]);
}

gboolean
lrg_backdrop_get_include_sun (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), FALSE);

	return self->include_sun;
}

void
lrg_backdrop_set_include_sun (LrgBackdrop *self,
                              gboolean     include_sun)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));

	include_sun = !!include_sun;
	if (self->include_sun == include_sun)
		return;
	self->include_sun = include_sun;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_INCLUDE_SUN]);
}

guint
lrg_backdrop_get_samples (LrgBackdrop *self)
{
	g_return_val_if_fail (LRG_IS_BACKDROP (self), 0);

	return self->samples;
}

void
lrg_backdrop_set_samples (LrgBackdrop *self,
                          guint        samples)
{
	g_return_if_fail (LRG_IS_BACKDROP (self));

	samples = CLAMP (samples, 1, 8);
	if (self->samples == samples)
		return;
	self->samples = samples;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SAMPLES]);
}

/* ==========================================================================
 * Sun
 * ========================================================================== */

static LrgBdVec
sun_position (LrgBackdrop *self)
{
	gfloat lat = RADIANS (self->latitude);
	gfloat dec = RADIANS (self->latitude < 0.0f ? -DECLINATION : DECLINATION);
	gfloat hour = self->time_of_day;
	gfloat angle;
	gfloat east;
	gfloat north;
	gfloat up;
	gfloat turn = RADIANS (self->sun_heading);

	if (hour >= 0.0f)
		angle = RADIANS ((hour - 12.0f) * 15.0f);
	else if (self->sky == LRG_BACKDROP_SKY_SUNSET)
		angle = acosf (bd_clamp ((sinf (RADIANS (4.0f)) - sinf (lat) * sinf (dec)) / (cosf (lat) * cosf (dec)),
		                         -1.0f, 1.0f));
	else
		angle = RADIANS (-30.0f);
	east = -cosf (dec) * sinf (angle);
	north = cosf (lat) * sinf (dec) - sinf (lat) * cosf (dec) * cosf (angle);
	up = sinf (lat) * sinf (dec) + cosf (lat) * cosf (dec) * cosf (angle);
	/* east is +X and north -Z */
	return bd_normalize (bd_vec (east * cosf (turn) - north * sinf (turn), up,
	                             -east * sinf (turn) - north * cosf (turn)));
}

static LrgBdSky *
make_sky (LrgBackdrop *self)
{
	LrgBdSky *sky = g_atomic_rc_box_new0 (LrgBdSky);
	gfloat gain = 1.0f;

	sky->sun = sun_position (self);
	sky->seed = self->seed;
	sky->haze = self->haze;
	sky->stars = self->stars;
	switch (self->sky)
	{
	case LRG_BACKDROP_SKY_CLOUDY:
		sky->cover = 0.5f;
		sky->cirrus = 0.25f;
		break;
	case LRG_BACKDROP_SKY_OVERCAST:
		sky->overcast = TRUE;
		break;
	case LRG_BACKDROP_SKY_SUNSET:
		sky->cover = 0.36f;
		sky->cirrus = 0.8f;
		break;
	case LRG_BACKDROP_SKY_CLEAR:
	default:
		sky->cirrus = 0.4f;
		break;
	}
	if (self->cloud_cover >= 0.0f)
	{
		sky->cover = self->cloud_cover;
		if (self->cloud_cover == 0.0f)
			sky->cirrus = 0.0f;
	}
	_lrg_bd_sky_prepare (sky);

	if (self->auto_exposure)
	{
		/* a white surface in the sun is white; without sun the sky is a
		 * bright grey.  Most of the way there, so that evening stays
		 * evening */
		gfloat sun = bd_max3 (sky->sun_ground);
		gfloat level = bd_luminance (sky->ambient_up);

		gain = 0.45f / MAX (level, 1e-6f);
		if (sun > 0.0f)
			gain = MIN (gain, 1.0f / sun);
		gain = MIN (powf (gain, 0.9f), sun > 0.0f ? 1.0f / sun : 1e6f);
		gain = MIN (gain, 90.0f);
	}
	sky->exposure = gain * exp2f (self->exposure);
	return sky;
}

/* the caller gives it back with g_atomic_rc_box_release() */
static LrgBdSky *
get_sky (LrgBackdrop *self)
{
	LrgBdSky *sky;
	SkyKey key;

	memset (&key, 0, sizeof (key));
	key.weather = (gint) self->sky;
	key.seed = self->seed;
	key.time_of_day = self->time_of_day;
	key.latitude = self->latitude;
	key.sun_heading = self->sun_heading;
	key.cloud_cover = self->cloud_cover;
	key.haze = self->haze;
	key.stars = self->stars;
	key.exposure = self->exposure;
	key.auto_exposure = self->auto_exposure;

	g_mutex_lock (&self->lock);
	if (self->last == NULL || memcmp (&key, &self->key, sizeof (key)) != 0)
	{
		g_clear_pointer (&self->last, g_atomic_rc_box_release);
		self->last = make_sky (self);
		self->key = key;
	}
	sky = g_atomic_rc_box_acquire (self->last);
	g_mutex_unlock (&self->lock);
	return sky;
}

void
lrg_backdrop_get_sun_direction (LrgBackdrop *self,
                                gfloat      *out_direction)
{
	LrgBdVec sun;

	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (out_direction != NULL);

	sun = self->scenery == LRG_BACKDROP_SCENERY_STUDIO ? _lrg_bd_studio_key (self->sun_heading, self->seed) :
	                                                     sun_position (self);
	out_direction[0] = sun.x;
	out_direction[1] = sun.y;
	out_direction[2] = sun.z;
}

void
lrg_backdrop_get_sun_color (LrgBackdrop *self,
                            gfloat      *out_rgb)
{
	LrgBdSky *sky = NULL;

	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (out_rgb != NULL);

	memset (out_rgb, 0, 3 * sizeof (gfloat));
	if (self->scenery == LRG_BACKDROP_SCENERY_STUDIO)
		return;
	sky = get_sky (self);
	out_rgb[0] = sky->sun_ground.x * sky->exposure;
	out_rgb[1] = sky->sun_ground.y * sky->exposure;
	out_rgb[2] = sky->sun_ground.z * sky->exposure;
	g_atomic_rc_box_release (sky);
}

/* the sun's colour as lights take it: display encoded, the brightest
 * component 1, and the rest as intensity */
static gfloat
sun_light (LrgBackdrop *self,
           gfloat      *out_color)
{
	gfloat rgb[3];
	gfloat intensity = 0.0f;
	guint c;

	lrg_backdrop_get_sun_color (self, rgb);
	for (c = 0; c < 3; c++)
	{
		rgb[c] = powf (MAX (rgb[c], 0.0f), 1.0f / 2.2f);
		intensity = MAX (intensity, rgb[c]);
	}
	for (c = 0; c < 3; c++)
		out_color[c] = intensity > 0.0f ? rgb[c] / intensity : 1.0f;
	return intensity;
}

void
lrg_backdrop_get_sun_light (LrgBackdrop    *self,
                            LrgLight3DDesc *out_light)
{
	gfloat direction[3];
	guint c;

	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (out_light != NULL);

	lrg_light3d_desc_init (out_light);
	lrg_backdrop_get_sun_direction (self, direction);
	out_light->kind = LRG_LIGHT3D_DIRECTIONAL;
	out_light->intensity = sun_light (self, out_light->color);
	out_light->enabled = out_light->intensity > 0.0f;
	out_light->cast_shadows = TRUE;
	/* the way the light travels */
	for (c = 0; c < 3; c++)
		out_light->direction[c] = -direction[c];
}

void
lrg_backdrop_apply_to_light (LrgBackdrop       *self,
                             LrgLightComponent *light)
{
	LrgEntity3D *entity;
	gfloat direction[3];
	gfloat color[3];
	gfloat rotation[4];
	gfloat intensity;
	gfloat yaw;
	gfloat pitch;

	g_return_if_fail (LRG_IS_BACKDROP (self));
	g_return_if_fail (LRG_IS_LIGHT_COMPONENT (light));

	intensity = sun_light (self, color);
	lrg_light_component_set_kind (light, LRG_LIGHT3D_DIRECTIONAL);
	lrg_light_component_set_color (light, color[0], color[1], color[2]);
	lrg_light_component_set_intensity (light, intensity);

	entity = lrg_component_get_entity (LRG_COMPONENT (light));
	if (entity == NULL)
		return;
	/* the entity's -Z points where the light goes: down from the sun */
	lrg_backdrop_get_sun_direction (self, direction);
	yaw = atan2f (direction[0], direction[2]);
	pitch = asinf (bd_clamp (-direction[1], -1.0f, 1.0f));
	rotation[0] = cosf (0.5f * yaw) * sinf (0.5f * pitch);
	rotation[1] = sinf (0.5f * yaw) * cosf (0.5f * pitch);
	rotation[2] = -sinf (0.5f * yaw) * sinf (0.5f * pitch);
	rotation[3] = cosf (0.5f * yaw) * cosf (0.5f * pitch);
	lrg_entity3d_set_rotation (entity, rotation);
}

/* ==========================================================================
 * Panorama
 * ========================================================================== */

typedef struct
{
	const LrgBackdrop *backdrop;
	const LrgBdSky    *sky;
	const LrgBdScene  *scene;
	LrgHdrImage       *behind;    /* the sky alone */
	gfloat            *sky_data;
	gfloat            *data;
	guint              width;
	guint              height;
	gfloat             pixel;     /* radians */
} Render;

/* the inverse of lrg_hdr_image_direction_to_uv() */
static LrgBdVec
pixel_direction (const Render *render,
                 gfloat        x,
                 gfloat        y)
{
	gfloat az = (x / render->width - 0.5f) * 2.0f * LRG_BD_PI;
	gfloat el = (0.5f - y / render->height) * LRG_BD_PI;

	return bd_vec (cosf (el) * sinf (az), sinf (el), -cosf (el) * cosf (az));
}

static LrgBdVec
sky_behind (LrgBdVec dir,
            gpointer user_data)
{
	const Render *render = (const Render *) user_data;
	LrgBdVec c;

	lrg_hdr_image_sample_direction (render->behind, &dir.x, &c.x);
	return c;
}

static void
sky_row (guint    y,
         gpointer user_data)
{
	Render *render = (Render *) user_data;
	guint x;

	for (x = 0; x < render->width; x++)
	{
		gfloat *out = render->sky_data + ((gsize) y * render->width + x) * 3;
		LrgBdVec c = _lrg_bd_sky_radiance (render->sky, pixel_direction (render, x + 0.5f, y + 0.5f),
		                                   render->pixel);

		memcpy (out, &c.x, 3 * sizeof (gfloat));
	}
}

static void
scene_row (guint    y,
           gpointer user_data)
{
	Render *render = (Render *) user_data;
	const LrgBdSky *sky = render->sky;
	const guint n = render->backdrop->samples;
	const gfloat weight = 1.0f / (n * n);
	/* a disc no smaller than a pixel or two, with the light of the real one */
	const gfloat radius = MAX (SUN_RADIUS, 1.5f * render->pixel);
	LrgBdVec disc = bd_mul (sky->sun_ground, 1.0f / (radius * radius));
	guint x;
	guint sx;
	guint sy;

	if (!render->backdrop->include_sun)
	{
		gfloat top = bd_max3 (disc);
		gfloat limit = 30.0f * bd_max3 (sky->sun_ground);

		if (top > limit)
			disc = bd_mul (disc, limit / top);
	}
	for (x = 0; x < render->width; x++)
	{
		gsize at = ((gsize) y * render->width + x) * 3;
		LrgBdVec behind;
		LrgBdVec sum = { 0.0f, 0.0f, 0.0f };

		memcpy (&behind.x, render->sky_data + at, 3 * sizeof (gfloat));
		for (sy = 0; sy < n; sy++)
			for (sx = 0; sx < n; sx++)
			{
				LrgBdVec dir = pixel_direction (render, x + (sx + 0.5f) / n, y + (sy + 0.5f) / n);
				LrgBdLayer front = _lrg_bd_scene_sample (render->scene, dir, render->pixel / n);
				LrgBdVec c = behind;
				gfloat mu = bd_dot (dir, sky->sun);

				if (mu > 0.99f && bd_max3 (disc) > 0.0f)
				{
					LrgBdVec off = bd_mad (dir, sky->sun, -1.0f);
					gfloat angle = sqrtf (bd_dot (off, off));

					c = bd_mad (c, disc, bd_smooth (radius + 0.5f * render->pixel, radius - 0.5f * render->pixel,
					                                angle));
				}
				sum = bd_mad (sum, bd_mad (front.color, c, 1.0f - front.alpha), weight);
			}
		sum = bd_mul (sum, sky->exposure);
		render->data[at + 0] = MAX (sum.x, 0.0f);
		render->data[at + 1] = MAX (sum.y, 0.0f);
		render->data[at + 2] = MAX (sum.z, 0.0f);
	}
}

static void
studio_row (guint    y,
            gpointer user_data)
{
	Render *render = (Render *) user_data;
	const guint n = render->backdrop->samples;
	const gfloat gain = exp2f (render->backdrop->exposure) / (n * n);
	guint x;
	guint sx;
	guint sy;

	for (x = 0; x < render->width; x++)
	{
		LrgBdVec sum = { 0.0f, 0.0f, 0.0f };

		for (sy = 0; sy < n; sy++)
			for (sx = 0; sx < n; sx++)
				sum = bd_mad (sum, _lrg_bd_studio_sample (pixel_direction (render, x + (sx + 0.5f) / n,
				                                                           y + (sy + 0.5f) / n),
				                                          render->backdrop->sun_heading, render->backdrop->seed,
				                                          render->pixel / n), gain);
		memcpy (render->data + ((gsize) y * render->width + x) * 3, &sum.x, 3 * sizeof (gfloat));
	}
}

LrgHdrImage *
lrg_backdrop_render (LrgBackdrop *self,
                     guint        width)
{
	LrgBdSky *sky = NULL;
	g_autoptr(LrgHdrImage) behind = NULL;
	LrgHdrImage *image;
	LrgBdScene *scene;
	Render render;

	g_return_val_if_fail (LRG_IS_BACKDROP (self), NULL);

	if (width < 16 || width > 8192)
		return NULL;
	width &= ~1u;
	memset (&render, 0, sizeof (render));
	render.backdrop = self;
	render.width = width;
	render.height = width / 2;
	render.pixel = LRG_BD_PI / render.height;
	image = lrg_hdr_image_new (render.width, render.height);
	render.data = lrg_hdr_image_get_data (image, NULL);
	if (self->scenery == LRG_BACKDROP_SCENERY_STUDIO)
	{
		lrg_parallel_rows (render.height, studio_row, &render);
		return image;
	}

	sky = get_sky (self);
	behind = lrg_hdr_image_new (render.width, render.height);
	render.sky = sky;
	render.behind = behind;
	render.sky_data = lrg_hdr_image_get_data (behind, NULL);
	lrg_parallel_rows (render.height, sky_row, &render);
	scene = _lrg_bd_scene_new (self->scenery, self->foreground, sky, sky_behind, &render);
	_lrg_bd_scene_set_snow (scene, self->snow);
	render.scene = scene;
	lrg_parallel_rows (render.height, scene_row, &render);
	_lrg_bd_scene_free (scene);
	g_atomic_rc_box_release (sky);
	return image;
}

LrgEnvironment *
lrg_backdrop_create_environment (LrgBackdrop *self,
                                 guint        width)
{
	g_autoptr(LrgHdrImage) image = NULL;
	LrgEnvironment *environment;
	gfloat rgb[3];
	guint c;

	g_return_val_if_fail (LRG_IS_BACKDROP (self), NULL);

	image = lrg_backdrop_render (self, width);
	if (image == NULL)
		return NULL;
	environment = lrg_environment_new ();
	lrg_environment_set_equirect (environment, image);
	lrg_environment_set_sky_source (environment, LRG_ENVIRONMENT_SKY_EQUIRECT);
	lrg_hdr_image_get_average (image, rgb);
	for (c = 0; c < 3; c++)
		rgb[c] = CLAMP (powf (MAX (rgb[c], 0.0f), 1.0f / 2.2f), 0.0f, 1.0f);
	lrg_environment_set_ambient (environment, rgb, 1.0f);
	return environment;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_backdrop_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgBackdrop *self = LRG_BACKDROP (object);

	switch (prop_id)
	{
	case PROP_SKY:
		g_value_set_enum (value, (gint) self->sky);
		break;
	case PROP_SCENERY:
		g_value_set_enum (value, (gint) self->scenery);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_TIME_OF_DAY:
		g_value_set_float (value, self->time_of_day);
		break;
	case PROP_LATITUDE:
		g_value_set_float (value, self->latitude);
		break;
	case PROP_SUN_HEADING:
		g_value_set_float (value, self->sun_heading);
		break;
	case PROP_CLOUD_COVER:
		g_value_set_float (value, self->cloud_cover);
		break;
	case PROP_HAZE:
		g_value_set_float (value, self->haze);
		break;
	case PROP_SNOW:
		g_value_set_float (value, self->snow);
		break;
	case PROP_STARS:
		g_value_set_float (value, self->stars);
		break;
	case PROP_EXPOSURE:
		g_value_set_float (value, self->exposure);
		break;
	case PROP_AUTO_EXPOSURE:
		g_value_set_boolean (value, self->auto_exposure);
		break;
	case PROP_INCLUDE_SUN:
		g_value_set_boolean (value, self->include_sun);
		break;
	case PROP_SAMPLES:
		g_value_set_uint (value, self->samples);
		break;
	case PROP_IMAGE_WIDTH:
		g_value_set_uint (value, self->image_width);
		break;
	case PROP_FOREGROUND:
		g_value_set_boolean (value, self->foreground);
		break;
	case PROP_LIGHT:
		g_value_set_string (value, self->light);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_backdrop_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgBackdrop *self = LRG_BACKDROP (object);

	switch (prop_id)
	{
	case PROP_SKY:
		lrg_backdrop_set_sky (self, (LrgBackdropSky) g_value_get_enum (value));
		break;
	case PROP_SCENERY:
		lrg_backdrop_set_scenery (self, (LrgBackdropScenery) g_value_get_enum (value));
		break;
	case PROP_SEED:
		lrg_backdrop_set_seed (self, g_value_get_uint (value));
		break;
	case PROP_TIME_OF_DAY:
		lrg_backdrop_set_time_of_day (self, g_value_get_float (value));
		break;
	case PROP_LATITUDE:
		lrg_backdrop_set_latitude (self, g_value_get_float (value));
		break;
	case PROP_SUN_HEADING:
		lrg_backdrop_set_sun_heading (self, g_value_get_float (value));
		break;
	case PROP_CLOUD_COVER:
		lrg_backdrop_set_cloud_cover (self, g_value_get_float (value));
		break;
	case PROP_HAZE:
		lrg_backdrop_set_haze (self, g_value_get_float (value));
		break;
	case PROP_SNOW:
		lrg_backdrop_set_snow (self, g_value_get_float (value));
		break;
	case PROP_STARS:
		if (self->stars != g_value_get_float (value))
		{
			self->stars = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_EXPOSURE:
		lrg_backdrop_set_exposure (self, g_value_get_float (value));
		break;
	case PROP_AUTO_EXPOSURE:
		lrg_backdrop_set_auto_exposure (self, g_value_get_boolean (value));
		break;
	case PROP_INCLUDE_SUN:
		lrg_backdrop_set_include_sun (self, g_value_get_boolean (value));
		break;
	case PROP_SAMPLES:
		lrg_backdrop_set_samples (self, g_value_get_uint (value));
		break;
	case PROP_FOREGROUND:
		if (self->foreground != g_value_get_boolean (value))
		{
			self->foreground = g_value_get_boolean (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_IMAGE_WIDTH:
		if (self->image_width != g_value_get_uint (value))
		{
			self->image_width = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_LIGHT:
		if (g_set_str (&self->light, g_value_get_string (value)))
			g_object_notify_by_pspec (object, pspec);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_backdrop_finalize (GObject *object)
{
	LrgBackdrop *self = LRG_BACKDROP (object);

	g_clear_pointer (&self->last, g_atomic_rc_box_release);
	g_mutex_clear (&self->lock);
	g_free (self->light);

	G_OBJECT_CLASS (lrg_backdrop_parent_class)->finalize (object);
}

static void
lrg_backdrop_class_init (LrgBackdropClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_backdrop_get_property;
	object_class->set_property = lrg_backdrop_set_property;
	object_class->finalize = lrg_backdrop_finalize;

	/**
	 * LrgBackdrop:sky:
	 *
	 * The weather.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SKY] = g_param_spec_enum ("sky", "Sky",
		"The weather.",
		LRG_TYPE_BACKDROP_SKY, LRG_BACKDROP_SKY_CLEAR, flags);
	/**
	 * LrgBackdrop:scenery:
	 *
	 * What stands around.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SCENERY] = g_param_spec_enum ("scenery", "Scenery",
		"What stands around.",
		LRG_TYPE_BACKDROP_SCENERY, LRG_BACKDROP_SCENERY_NONE, flags);
	/**
	 * LrgBackdrop:seed:
	 *
	 * Decides every cloud, tree and window.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", "Seed",
		"Decides every cloud, tree and window.",
		0, G_MAXUINT32, 0, flags);
	/**
	 * LrgBackdrop:time-of-day:
	 *
	 * The hour, or -1 for what suits the sky.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TIME_OF_DAY] = g_param_spec_float ("time-of-day", "Time of day",
		"The hour, or -1 for what suits the sky.",
		LRG_BACKDROP_AUTO, G_MAXFLOAT, LRG_BACKDROP_AUTO, flags);
	/**
	 * LrgBackdrop:latitude:
	 *
	 * Degrees north; how high the sun climbs.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LATITUDE] = g_param_spec_float ("latitude", "Latitude",
		"Degrees north; how high the sun climbs.",
		-66.0f, 66.0f, 45.0f, flags);
	/**
	 * LrgBackdrop:sun-heading:
	 *
	 * Turn of the path of the sun in degrees.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SUN_HEADING] = g_param_spec_float ("sun-heading", "Sun heading",
		"Turn of the path of the sun in degrees.",
		-G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);
	/**
	 * LrgBackdrop:cloud-cover:
	 *
	 * Share of the sky under cloud, or -1 for what suits the sky.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CLOUD_COVER] = g_param_spec_float ("cloud-cover", "Cloud cover",
		"Share of the sky under cloud, or -1 for what suits the sky.",
		LRG_BACKDROP_AUTO, 1.0f, LRG_BACKDROP_AUTO, flags);
	/**
	 * LrgBackdrop:stars:
	 *
	 * How bright the stars are when the sun is down; 0 for none. In a picture
	 * with few pixels they are larger than they should be.
	 *
	 * Since: 0.34
	 */
	properties[PROP_STARS] = g_param_spec_float ("stars", "Stars", "Brightness of the stars", 0.0f, 100.0f, 1.0f,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgBackdrop:haze:
	 *
	 * From mountain air (0) to fog (1).
	 *
	 * Since: 0.34
	 */
	properties[PROP_HAZE] = g_param_spec_float ("haze", "Haze",
		"From mountain air (0) to fog (1).",
		0.0f, 1.0f, 0.3f, flags);
	/**
	 * LrgBackdrop:snow:
	 *
	 * Snow on ground, slopes and trees: 0 none, 0.5 in patches, 1 all of it.  A city and a
	 * studio have none.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SNOW] = g_param_spec_float ("snow", "Snow",
		"Snow on ground, slopes and trees, from none (0) to all of it (1).",
		0.0f, 1.0f, 0.0f, flags);
	/**
	 * LrgBackdrop:exposure:
	 *
	 * Exposure compensation in stops.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EXPOSURE] = g_param_spec_float ("exposure", "Exposure",
		"Exposure compensation in stops.",
		-32.0f, 32.0f, 0.0f, flags);
	/**
	 * LrgBackdrop:auto-exposure:
	 *
	 * Whether dim hours are brightened.
	 *
	 * Since: 0.34
	 */
	properties[PROP_AUTO_EXPOSURE] = g_param_spec_boolean ("auto-exposure", "Auto exposure",
		"Whether dim hours are brightened.",
		TRUE, flags);
	/**
	 * LrgBackdrop:include-sun:
	 *
	 * Whether the image holds the full light of the sun.
	 *
	 * Since: 0.34
	 */
	properties[PROP_INCLUDE_SUN] = g_param_spec_boolean ("include-sun", "Include sun",
		"Whether the image holds the full light of the sun.",
		FALSE, flags);
	/**
	 * LrgBackdrop:samples:
	 *
	 * Samples of the scenery per pixel along each axis.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SAMPLES] = g_param_spec_uint ("samples", "Samples",
		"Samples of the scenery per pixel along each axis.",
		1, 8, 2, flags);
	/**
	 * LrgBackdrop:image-width:
	 *
	 * How wide the image is when an environment paints it from a file.
	 *
	 * Since: 0.34
	 */
	properties[PROP_IMAGE_WIDTH] = g_param_spec_uint ("image-width", "Image width",
		"Width of the sky image of a file.",
		16, 8192, 2048, flags);
	/**
	 * LrgBackdrop:foreground:
	 *
	 * Whether what is near is painted too: trees, hedges, the first hills.
	 * Without it only what stands at the horizon remains, for a scene that has
	 * land of its own (#LrgLandscapeComponent).
	 *
	 * Since: 0.34
	 */
	properties[PROP_FOREGROUND] = g_param_spec_boolean ("foreground", "Foreground",
		"Whether trees and hills nearby are painted.",
		TRUE, flags);
	/**
	 * LrgBackdrop:light:
	 *
	 * The name of the light in a level that is the sun of this backdrop:
	 * instantiating the level gives it the direction and colour.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LIGHT] = g_param_spec_string ("light", "Light",
		"Name of the light that is the sun.",
		NULL, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_backdrop_init (LrgBackdrop *self)
{
	self->foreground = TRUE;
	g_mutex_init (&self->lock);
	self->time_of_day = LRG_BACKDROP_AUTO;
	self->cloud_cover = LRG_BACKDROP_AUTO;
	self->latitude = 45.0f;
	self->haze = 0.3f;
	self->stars = 1.0f;
	self->auto_exposure = TRUE;
	self->samples = 2;
	self->image_width = 2048;
}

LrgBackdrop *
lrg_backdrop_new (LrgBackdropSky     sky,
                  LrgBackdropScenery scenery)
{
	return (LrgBackdrop *) g_object_new (LRG_TYPE_BACKDROP, "sky", sky, "scenery", scenery, NULL);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static LrgBackdrop *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           GError      **error)
{
	g_autoptr(LrgBackdrop) self = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_NONE);

	if (!_lrg_object_yaml_read (G_OBJECT (self), data, length, source, NULL, LRG_ENVIRONMENT_ERROR,
	                            LRG_ENVIRONMENT_ERROR_PARSE, error))
		return NULL;
	return (LrgBackdrop *) g_steal_pointer (&self);
}

LrgBackdrop *
lrg_backdrop_new_from_data (const gchar  *data,
                            gssize        length,
                            GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", error);
}

LrgBackdrop *
lrg_backdrop_new_from_file (const gchar  *path,
                            GError      **error)
{
	g_autofree gchar *contents = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	return load_text (contents, (gssize) length, path, error);
}

gboolean
lrg_backdrop_save_to_file (LrgBackdrop  *self,
                           const gchar  *path,
                           GError      **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_BACKDROP (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = _lrg_object_yaml_write (G_OBJECT (self), "sky");
	return lrg_data_yaml_to_file (root, path, error);
}

LrgHdrImage *
_lrg_backdrop_load_image (const gchar  *path,
                          GError      **error)
{
	LrgAssetCache          *cache = lrg_asset_cache_get_default ();
	g_autoptr(LrgAssetKey)  key = lrg_asset_key_new ("backdrop", IMAGE_VERSION);
	g_autoptr(LrgBackdrop)  self = lrg_backdrop_new_from_file (path, error);
	g_autoptr(GBytes)       bytes = NULL;
	g_autoptr(GBytes)       made = NULL;
	LrgHdrImage            *image;
	const gfloat           *pixels;
	guint32                 size[2];
	guint8                 *data;
	gsize                   length = 0;
	gsize                   i;

	if (self == NULL)
		return NULL;
	if (lrg_asset_key_add_file (key, path))
		bytes = lrg_asset_cache_load (cache, key);
	if (bytes != NULL)
	{
		const guint8 *from = (const guint8 *) g_bytes_get_data (bytes, &length);

		if (length > sizeof size)
			memcpy (size, from, sizeof size);
		else
			memset (size, 0, sizeof size);
		if (size[0] >= 16 && size[0] <= 8192 && size[1] >= 1 && size[1] <= 8192 &&
		    length == sizeof size + (gsize) size[0] * size[1] * 3 * sizeof (gfloat))
		{
			image = lrg_hdr_image_new (size[0], size[1]);
			memcpy (lrg_hdr_image_get_data (image, NULL), from + sizeof size, length - sizeof size);
			pixels = lrg_hdr_image_get_data (image, &length);
			for (i = 0; i < length && isfinite (pixels[i]); i++)
				;
			if (i == length)
				return image;
			g_object_unref (image);
		}
	}
	image = lrg_backdrop_render (self, self->image_width);
	if (image == NULL)
	{
		g_set_error (error, LRG_ENVIRONMENT_ERROR, LRG_ENVIRONMENT_ERROR_SOURCE, "%s: a picture %u wide", path,
		             self->image_width);
		return NULL;
	}
	size[0] = lrg_hdr_image_get_width (image);
	size[1] = lrg_hdr_image_get_height (image);
	pixels = lrg_hdr_image_get_data (image, &length);
	data = (guint8 *) g_malloc (sizeof size + length * sizeof (gfloat));
	memcpy (data, size, sizeof size);
	memcpy (data + sizeof size, pixels, length * sizeof (gfloat));
	made = g_bytes_new_take (data, sizeof size + length * sizeof (gfloat));
	(void) lrg_asset_cache_store (cache, key, made);
	return image;
}
