/* test-backdrop.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBackdrop: the path and the colour of the sun, the panorama (finite,
 * repeatable, without a seam, with the sun where it should be and as much
 * light as it should have), the environment and the light made from it.
 * Nothing here needs a display.
 */

#include <math.h>
#include <string.h>
#include <glib.h>
#include <libregnum.h>

static gfloat
largest (const gfloat *rgb)
{
	return MAX (rgb[0], MAX (rgb[1], rgb[2]));
}

/* ==========================================================================
 * Settings and sun
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_CITY);
	g_autoptr(GObject) made = NULL;
	gfloat hour;
	gint scenery;

	g_assert_cmpint (lrg_backdrop_get_sky (backdrop), ==, LRG_BACKDROP_SKY_CLOUDY);
	g_assert_cmpint (lrg_backdrop_get_scenery (backdrop), ==, LRG_BACKDROP_SCENERY_CITY);
	g_assert_cmpfloat (lrg_backdrop_get_time_of_day (backdrop), ==, LRG_BACKDROP_AUTO);
	g_assert_cmpfloat (lrg_backdrop_get_cloud_cover (backdrop), ==, LRG_BACKDROP_AUTO);
	lrg_backdrop_set_time_of_day (backdrop, 25.5f);
	g_assert_cmpfloat (lrg_backdrop_get_time_of_day (backdrop), ==, 1.5f);
	lrg_backdrop_set_time_of_day (backdrop, -7.0f);
	g_assert_cmpfloat (lrg_backdrop_get_time_of_day (backdrop), ==, LRG_BACKDROP_AUTO);
	lrg_backdrop_set_cloud_cover (backdrop, 3.0f);
	g_assert_cmpfloat (lrg_backdrop_get_cloud_cover (backdrop), ==, 1.0f);
	lrg_backdrop_set_haze (backdrop, -1.0f);
	g_assert_cmpfloat (lrg_backdrop_get_haze (backdrop), ==, 0.0f);
	lrg_backdrop_set_latitude (backdrop, 90.0f);
	g_assert_cmpfloat (lrg_backdrop_get_latitude (backdrop), ==, 66.0f);
	lrg_backdrop_set_samples (backdrop, 99);
	g_assert_cmpuint (lrg_backdrop_get_samples (backdrop), ==, 8);
	g_object_set (backdrop, "time-of-day", 9.0f, "scenery", LRG_BACKDROP_SCENERY_MEADOW, NULL);
	g_object_get (backdrop, "time-of-day", &hour, "scenery", &scenery, NULL);
	g_assert_cmpfloat (hour, ==, 9.0f);
	g_assert_cmpint (scenery, ==, LRG_BACKDROP_SCENERY_MEADOW);

	made = g_object_new (LRG_TYPE_BACKDROP, "seed", 7u, "sun-heading", 30.0f, NULL);
	g_assert_cmpuint (lrg_backdrop_get_seed (LRG_BACKDROP (made)), ==, 7);

	g_assert_null (lrg_backdrop_render (backdrop, 8));
	g_assert_null (lrg_backdrop_render (backdrop, 10000));
	g_assert_null (lrg_backdrop_create_environment (backdrop, 0));
}

/* a level with land of its own wants the sky and the mountains only */
static void
test_foreground (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_MEADOW);
	g_autoptr(LrgHdrImage) all = NULL;
	g_autoptr(LrgHdrImage) bare = NULL;
	gfloat                 a[3], b[3];
	gboolean               on = FALSE;
	guint                  x, y, sky = 0, land = 0;

	g_object_get (backdrop, "foreground", &on, NULL);
	g_assert_true (on);
	all = lrg_backdrop_render (backdrop, 256);
	g_object_set (backdrop, "foreground", FALSE, NULL);
	bare = lrg_backdrop_render (backdrop, 256);
	g_assert_nonnull (all);
	g_assert_nonnull (bare);
	for (y = 0; y < 128; y++)
		for (x = 0; x < 256; x++)
		{
			lrg_hdr_image_get_pixel (all, x, y, a);
			lrg_hdr_image_get_pixel (bare, x, y, b);
			if (fabsf (a[0] - b[0]) + fabsf (a[1] - b[1]) + fabsf (a[2] - b[2]) < 1e-3f)
				continue;
			if (y < 32)
				sky++;
			else
				land++;
		}
	g_assert_cmpuint (sky, ==, 0);
	g_assert_cmpuint (land, >, 200);
}

static void
test_sun_path (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_NONE);
	gfloat d[3];
	gfloat last = -1.0f;
	gfloat hour;

	/* noon: 60 degrees high at latitude 45, over +Z */
	lrg_backdrop_set_time_of_day (backdrop, 12.0f);
	lrg_backdrop_get_sun_direction (backdrop, d);
	g_assert_cmpfloat_with_epsilon (d[0], 0.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (d[1], sinf (60.0f * (gfloat) G_PI / 180.0f), 1e-4f);
	g_assert_cmpfloat (d[2], >, 0.4f);
	/* turned by 90 degrees it stands over +X */
	lrg_backdrop_set_sun_heading (backdrop, 90.0f);
	lrg_backdrop_get_sun_direction (backdrop, d);
	g_assert_cmpfloat_with_epsilon (d[0], 0.5f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (d[2], 0.0f, 1e-4f);
	lrg_backdrop_set_sun_heading (backdrop, 0.0f);

	/* it climbs all morning, from +X */
	for (hour = 0.0f; hour <= 12.0f; hour += 1.0f)
	{
		lrg_backdrop_set_time_of_day (backdrop, hour);
		lrg_backdrop_get_sun_direction (backdrop, d);
		g_assert_cmpfloat_with_epsilon (d[0] * d[0] + d[1] * d[1] + d[2] * d[2], 1.0f, 1e-4f);
		g_assert_cmpfloat (d[1], >, last);
		last = d[1];
		if (hour > 0.0f && hour < 12.0f)
			g_assert_cmpfloat (d[0], >, 0.0f);
	}
	/* sunset by itself: low in the west */
	lrg_backdrop_set_sky (backdrop, LRG_BACKDROP_SKY_SUNSET);
	lrg_backdrop_set_time_of_day (backdrop, LRG_BACKDROP_AUTO);
	lrg_backdrop_get_sun_direction (backdrop, d);
	g_assert_cmpfloat_with_epsilon (d[1], sinf (4.0f * (gfloat) G_PI / 180.0f), 1e-3f);
	g_assert_cmpfloat (d[0], <, -0.8f);
}

static void
test_sun_color (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_NONE);
	LrgLight3DDesc light;
	gfloat noon[3];
	gfloat rgb[3];
	gfloat d[3];

	lrg_backdrop_get_sun_color (backdrop, noon);
	/* a white surface in the sun is white, a little warm */
	g_assert_cmpfloat (noon[0], >, 0.85f);
	g_assert_cmpfloat (noon[0], <=, 1.001f);
	g_assert_cmpfloat (noon[2], >, 0.6f);
	g_assert_cmpfloat (noon[0], >, noon[2]);

	lrg_backdrop_set_exposure (backdrop, 1.0f);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat_with_epsilon (rgb[1], 2.0f * noon[1], 1e-4f);
	lrg_backdrop_set_exposure (backdrop, 0.0f);

	/* evening: red, and dimmer than noon when nobody evens it out */
	lrg_backdrop_set_sky (backdrop, LRG_BACKDROP_SKY_SUNSET);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat (rgb[0], >, 5.0f * rgb[2]);
	lrg_backdrop_set_auto_exposure (backdrop, FALSE);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat (rgb[0], <, 0.7f * noon[0]);
	lrg_backdrop_set_auto_exposure (backdrop, TRUE);

	/* the light travels away from the sun; its colour and intensity give
	 * the linear colour back the way the renderer decodes them */
	lrg_backdrop_get_sun_color (backdrop, rgb);
	lrg_backdrop_get_sun_light (backdrop, &light);
	lrg_backdrop_get_sun_direction (backdrop, d);
	g_assert_true (light.enabled);
	g_assert_true (light.cast_shadows);
	g_assert_cmpint (light.kind, ==, LRG_LIGHT3D_DIRECTIONAL);
	g_assert_cmpfloat_with_epsilon (light.direction[1], -d[1], 1e-6f);
	g_assert_cmpfloat_with_epsilon (powf (light.color[1] * light.intensity, 2.2f), rgb[1], 1e-4f);
	g_assert_cmpfloat_with_epsilon (largest (light.color), 1.0f, 1e-5f);

	lrg_backdrop_set_sky (backdrop, LRG_BACKDROP_SKY_OVERCAST);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat (largest (rgb), ==, 0.0f);
	lrg_backdrop_get_sun_light (backdrop, &light);
	g_assert_false (light.enabled);
	lrg_backdrop_set_sky (backdrop, LRG_BACKDROP_SKY_CLEAR);
	lrg_backdrop_set_time_of_day (backdrop, 0.0f);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat (largest (rgb), ==, 0.0f);
	lrg_backdrop_set_time_of_day (backdrop, 12.0f);
	lrg_backdrop_set_scenery (backdrop, LRG_BACKDROP_SCENERY_STUDIO);
	lrg_backdrop_get_sun_color (backdrop, rgb);
	g_assert_cmpfloat (largest (rgb), ==, 0.0f);
}

/* the sky is kept between calls: every setting must still reach it */
static void
test_sun_follows_settings (void)
{
	static const struct { const gchar *name; gfloat value; } steps[] = {
		{ "time-of-day", 8.0f }, { "latitude", 10.0f }, { "haze", 0.9f }, { "exposure", -1.0f }, { "cloud-cover", 1.0f },
		{ "sun-heading", 40.0f }
	};
	g_autoptr(LrgBackdrop) kept = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_NONE);
	g_autoptr(LrgHdrImage) image = NULL;
	guint i;
	guint k;

	for (i = 0; i <= G_N_ELEMENTS (steps); i++)
	{
		g_autoptr(LrgBackdrop) fresh = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_NONE);
		g_autoptr(LrgHdrImage) a = NULL;
		g_autoptr(LrgHdrImage) b = NULL;
		gfloat before[3];
		gfloat after[3];
		gsize n;

		lrg_backdrop_get_sun_color (kept, before);
		if (i < G_N_ELEMENTS (steps))
			g_object_set (kept, steps[i].name, (gdouble) steps[i].value, NULL);
		else
			g_object_set (kept, "auto-exposure", FALSE, "seed", 9u, NULL);
		for (k = 0; k <= i && k < G_N_ELEMENTS (steps); k++)
			g_object_set (fresh, steps[k].name, (gdouble) steps[k].value, NULL);
		if (i == G_N_ELEMENTS (steps))
			g_object_set (fresh, "auto-exposure", FALSE, "seed", 9u, NULL);
		lrg_backdrop_get_sun_color (kept, before);
		lrg_backdrop_get_sun_color (fresh, after);
		g_assert_cmpmem (before, sizeof (before), after, sizeof (after));
		a = lrg_backdrop_render (kept, 32);
		b = lrg_backdrop_render (fresh, 32);
		lrg_hdr_image_get_data (a, &n);
		g_assert_cmpmem (lrg_hdr_image_get_data (a, NULL), n * sizeof (gfloat),
		                 lrg_hdr_image_get_data (b, NULL), n * sizeof (gfloat));
		/* and the step did change the picture */
		if (image != NULL)
			g_assert_cmpint (memcmp (lrg_hdr_image_get_data (a, NULL), lrg_hdr_image_get_data (image, NULL),
			                         n * sizeof (gfloat)), !=, 0);
		g_set_object (&image, a);
	}
}

/* the mean of the picture just below the horizon: the ground */
static gfloat
ground_light (LrgBackdrop *backdrop)
{
	g_autoptr(LrgHdrImage) image = lrg_backdrop_render (backdrop, 256);
	const gfloat *data = lrg_hdr_image_get_data (image, NULL);
	gfloat sum = 0.0f;
	guint x;
	guint y;

	for (y = 72; y < 100; y++)
		for (x = 0; x < 256; x++)
			sum += data[(y * 256 + x) * 3 + 1];
	return sum / (256.0f * 28.0f);
}

/* snow lies on the ground of every scenery that has some, more with more of it */
static void
test_snow (void)
{
	static const LrgBackdropScenery sceneries[] = {
		LRG_BACKDROP_SCENERY_NONE, LRG_BACKDROP_SCENERY_MOUNTAINS, LRG_BACKDROP_SCENERY_MEADOW, LRG_BACKDROP_SCENERY_FOREST
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sceneries); i++)
	{
		g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, sceneries[i]);
		gfloat none;
		gfloat some;
		gfloat all;

		g_assert_cmpfloat (lrg_backdrop_get_snow (backdrop), ==, 0.0f);
		g_object_set (backdrop, "auto-exposure", FALSE, NULL);
		none = ground_light (backdrop);
		lrg_backdrop_set_snow (backdrop, 0.5f);
		some = ground_light (backdrop);
		lrg_backdrop_set_snow (backdrop, 7.0f);
		g_assert_cmpfloat (lrg_backdrop_get_snow (backdrop), ==, 1.0f);
		all = ground_light (backdrop);
		g_assert_cmpfloat (some, >, 1.1f * none);
		g_assert_cmpfloat (all, >, 1.1f * some);
		lrg_backdrop_set_snow (backdrop, 0.0f);
		g_assert_cmpfloat (ground_light (backdrop), ==, none);
	}
}

static void
test_light_component (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_NONE);
	g_autoptr(LrgLightComponent) light = lrg_light_component_new ();
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();
	gfloat hour;

	/* without an entity there is nothing to turn */
	lrg_backdrop_apply_to_light (backdrop, light);
	g_assert_cmpint (lrg_light_component_get_kind (light), ==, LRG_LIGHT3D_DIRECTIONAL);
	g_assert_cmpfloat (lrg_light_component_get_intensity (light), >, 0.9f);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (light));
	for (hour = 6.0f; hour <= 18.0f; hour += 3.0f)
	{
		LrgLight3DDesc from_entity;
		LrgLight3DDesc direct;
		guint c;

		lrg_backdrop_set_time_of_day (backdrop, hour);
		lrg_backdrop_apply_to_light (backdrop, light);
		lrg_light3d_desc_init (&from_entity);
		lrg_light_component_fill_desc (light, &from_entity);
		lrg_backdrop_get_sun_light (backdrop, &direct);
		for (c = 0; c < 3; c++)
		{
			g_assert_cmpfloat_with_epsilon (from_entity.direction[c], direct.direction[c], 1e-4f);
			g_assert_cmpfloat_with_epsilon (from_entity.color[c], direct.color[c], 1e-4f);
		}
	}
}

/* ==========================================================================
 * Panorama
 * ========================================================================== */

static void
test_all_scenes (void)
{
	guint sky;
	guint scenery;

	for (scenery = 0; scenery <= LRG_BACKDROP_SCENERY_STUDIO; scenery++)
		for (sky = 0; sky <= LRG_BACKDROP_SKY_SUNSET; sky++)
		{
			g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new ((LrgBackdropSky) sky, (LrgBackdropScenery) scenery);
			g_autoptr(LrgHdrImage) image = NULL;
			const gfloat *data;
			gfloat average[3];
			gdouble seam = 0.0;
			gdouble inside = 0.0;
			gsize n;
			gsize i;
			guint y;

			lrg_backdrop_set_samples (backdrop, 1);
			lrg_backdrop_set_seed (backdrop, 11 * sky + scenery);
			image = lrg_backdrop_render (backdrop, 256);
			g_assert_nonnull (image);
			g_assert_cmpuint (lrg_hdr_image_get_width (image), ==, 256);
			g_assert_cmpuint (lrg_hdr_image_get_height (image), ==, 128);
			data = lrg_hdr_image_get_data (image, &n);
			for (i = 0; i < n; i++)
			{
				g_assert_true (isfinite (data[i]));
				g_assert_cmpfloat (data[i], >=, 0.0f);
			}
			lrg_hdr_image_get_average (image, average);
			g_test_message ("sky %u scenery %u: %.3f %.3f %.3f", sky, scenery, average[0], average[1], average[2]);
			g_assert_cmpfloat (average[1], >, 0.02f);
			g_assert_cmpfloat (average[1], <, 2.0f);

			/* the left edge continues the right one, as well as any two
			 * columns do.  Only the sky, which is smooth enough to tell */
			for (y = 0; y < 50; y++)
			{
				const gfloat *row = data + (gsize) y * 256 * 3;

				seam += fabsf (row[255 * 3 + 1] - row[1]);
				inside += fabsf (row[40 * 3 + 1] - row[41 * 3 + 1]) + fabsf (row[90 * 3 + 1] - row[91 * 3 + 1]) +
				          fabsf (row[170 * 3 + 1] - row[171 * 3 + 1]) + fabsf (row[210 * 3 + 1] - row[211 * 3 + 1]);
			}
			g_assert_cmpfloat (seam, <, 2.0 * inside + 0.4);
		}
}

static void
test_repeatable (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_FOREST);
	g_autoptr(LrgHdrImage) a = lrg_backdrop_render (backdrop, 128);
	g_autoptr(LrgHdrImage) b = lrg_backdrop_render (backdrop, 128);
	g_autoptr(LrgHdrImage) c = NULL;
	const gfloat *pa;
	const gfloat *pc;
	gsize n;
	gsize i;
	guint changed = 0;

	pa = lrg_hdr_image_get_data (a, &n);
	g_assert_cmpmem (pa, n * sizeof (gfloat), lrg_hdr_image_get_data (b, NULL), n * sizeof (gfloat));
	lrg_backdrop_set_seed (backdrop, 5);
	c = lrg_backdrop_render (backdrop, 128);
	pc = lrg_hdr_image_get_data (c, NULL);
	for (i = 0; i < n; i += 3)
		if (fabsf (pa[i] - pc[i]) > 0.01f)
			changed++;
	g_assert_cmpuint (changed, >, n / 3 / 4);
}

/* the light a surface facing @axis gets, over pi */
static void
irradiance (LrgHdrImage  *image,
            const gfloat *axis,
            gdouble      *out)
{
	guint w = lrg_hdr_image_get_width (image);
	guint h = lrg_hdr_image_get_height (image);
	const gfloat *data = lrg_hdr_image_get_data (image, NULL);
	guint x;
	guint y;
	guint c;

	out[0] = out[1] = out[2] = 0.0;
	for (y = 0; y < h; y++)
	{
		gdouble el = (0.5 - (y + 0.5) / h) * G_PI;
		gdouble area = cos (el) * (G_PI / h) * (2.0 * G_PI / w);

		for (x = 0; x < w; x++)
		{
			gdouble az = ((x + 0.5) / w - 0.5) * 2.0 * G_PI;
			gdouble cosine = cos (el) * sin (az) * axis[0] + sin (el) * axis[1] - cos (el) * cos (az) * axis[2];

			if (cosine > 0.0)
				for (c = 0; c < 3; c++)
					out[c] += data[((gsize) y * w + x) * 3 + c] * cosine * area / G_PI;
		}
	}
}

static void
test_sun_in_image (void)
{
	const gfloat hours[3] = { 8.0f, 12.0f, 16.5f };
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLOUDY, LRG_BACKDROP_SCENERY_NONE);
		g_autoptr(LrgHdrImage) without = NULL;
		g_autoptr(LrgHdrImage) with = NULL;
		const gfloat *data;
		gfloat sun[3];
		gfloat color[3];
		gfloat dir[3];
		gdouble a[3];
		gdouble b[3];
		gsize n;
		gsize k;
		gsize best = 0;
		gfloat u;
		gfloat v;

		lrg_backdrop_set_time_of_day (backdrop, hours[i]);
		lrg_backdrop_get_sun_direction (backdrop, dir);
		lrg_backdrop_get_sun_color (backdrop, sun);
		without = lrg_backdrop_render (backdrop, 512);
		/* the brightest pixel is the sun, and no cloud is in front */
		data = lrg_hdr_image_get_data (without, &n);
		for (k = 1; k < n; k += 3)
			if (data[k] > data[best + 1])
				best = k - 1;
		lrg_hdr_image_direction_to_uv (dir, &u, &v);
		/* at noon it stands on the edge of the image, on either side */
		u = fabsf ((best / 3 % 512 + 0.5f) / 512.0f - u);
		g_assert_cmpfloat (MIN (u, 1.0f - u), <, 0.01f);
		g_assert_cmpfloat_with_epsilon ((best / 3 / 512 + 0.5f) / 256.0f, v, 0.01f);

		/* with its full light the image alone gives what the light would */
		lrg_backdrop_set_include_sun (backdrop, TRUE);
		with = lrg_backdrop_render (backdrop, 512);
		irradiance (without, dir, a);
		irradiance (with, dir, b);
		color[0] = (gfloat) (b[0] - a[0]);
		color[1] = (gfloat) (b[1] - a[1]);
		g_test_message ("at %.1f: the disc adds %.3f %.3f, the light is %.3f %.3f", hours[i], color[0], color[1],
		                sun[0], sun[1]);
		g_assert_cmpfloat_with_epsilon (color[0], sun[0], 0.08f * sun[0]);
		g_assert_cmpfloat_with_epsilon (color[1], sun[1], 0.08f * sun[1]);
	}
}

/* noon is brighter than evening is brighter than night, unless evened out */
static void
test_time (void)
{
	const gfloat hours[4] = { 12.0f, 18.7f, 19.6f, 0.0f };
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_NONE);
	gfloat last = 1e9f;
	guint i;

	lrg_backdrop_set_auto_exposure (backdrop, FALSE);
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgHdrImage) image = NULL;
		gfloat average[3];

		lrg_backdrop_set_time_of_day (backdrop, hours[i]);
		image = lrg_backdrop_render (backdrop, 64);
		lrg_hdr_image_get_average (image, average);
		g_test_message ("%.1f h: %.5f", hours[i], average[1]);
		g_assert_cmpfloat (average[1], <, 0.7f * last);
		g_assert_cmpfloat (average[1], >, 0.0f);
		last = average[1];
	}
	/* a clear day is blue above */
	lrg_backdrop_set_time_of_day (backdrop, 12.0f);
	{
		g_autoptr(LrgHdrImage) image = lrg_backdrop_render (backdrop, 128);
		const gfloat north[3] = { 0.0f, 0.7f, -0.7f };
		gfloat rgb[3];

		lrg_hdr_image_sample_direction (image, north, rgb);
		g_assert_cmpfloat (rgb[2], >, 1.8f * rgb[0]);
	}
}

static void
test_studio (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_STUDIO);
	g_autoptr(LrgHdrImage) image = lrg_backdrop_render (backdrop, 256);
	g_autoptr(LrgHdrImage) night = NULL;
	gfloat key[3];
	gfloat rgb[3];
	gsize n;

	lrg_backdrop_get_sun_direction (backdrop, key);
	lrg_hdr_image_sample_direction (image, key, rgb);
	g_assert_cmpfloat (rgb[1], >, 5.0f);
	/* the time does not matter, the heading does */
	lrg_backdrop_set_time_of_day (backdrop, 0.0f);
	night = lrg_backdrop_render (backdrop, 256);
	lrg_hdr_image_get_data (image, &n);
	g_assert_cmpmem (lrg_hdr_image_get_data (image, NULL), n * sizeof (gfloat),
	                 lrg_hdr_image_get_data (night, NULL), n * sizeof (gfloat));
	lrg_backdrop_set_sun_heading (backdrop, 180.0f);
	{
		g_autoptr(LrgHdrImage) turned = lrg_backdrop_render (backdrop, 256);

		lrg_hdr_image_sample_direction (turned, key, rgb);
		g_assert_cmpfloat (rgb[1], <, 5.0f);
		lrg_backdrop_get_sun_direction (backdrop, key);
		lrg_hdr_image_sample_direction (turned, key, rgb);
		g_assert_cmpfloat (rgb[1], >, 5.0f);
	}
}

static void
test_environment (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_MEADOW);
	g_autoptr(LrgEnvironment) environment = lrg_backdrop_create_environment (backdrop, 128);
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat above[3];
	gfloat below[3];
	gfloat sh[LRG_ENVIRONMENT_SH_FLOATS];

	g_assert_nonnull (environment);
	g_assert_cmpint (lrg_environment_get_sky_source (environment), ==, LRG_ENVIRONMENT_SKY_EQUIRECT);
	g_assert_nonnull (lrg_environment_get_equirect (environment));
	lrg_environment_compute_sh (environment, 32, sh);
	lrg_environment_sample_diffuse (environment, up, above);
	lrg_environment_sample_diffuse (environment, down, below);
	/* blue from the sky, green from the grass */
	g_assert_cmpfloat (above[2], >, above[0]);
	g_assert_cmpfloat (below[1], >, below[2]);
	g_assert_cmpfloat (below[1], >, below[0]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/backdrop/settings", test_settings);
	g_test_add_func ("/backdrop/foreground", test_foreground);
	g_test_add_func ("/backdrop/sun/path", test_sun_path);
	g_test_add_func ("/backdrop/sun/color", test_sun_color);
	g_test_add_func ("/backdrop/sun/snow", test_snow);
	g_test_add_func ("/backdrop/sun/component", test_light_component);
	g_test_add_func ("/backdrop/sun/follows-settings", test_sun_follows_settings);
	g_test_add_func ("/backdrop/image/all-scenes", test_all_scenes);
	g_test_add_func ("/backdrop/image/repeatable", test_repeatable);
	g_test_add_func ("/backdrop/image/sun", test_sun_in_image);
	g_test_add_func ("/backdrop/image/time", test_time);
	g_test_add_func ("/backdrop/image/studio", test_studio);
	g_test_add_func ("/backdrop/environment", test_environment);

	return g_test_run ();
}
