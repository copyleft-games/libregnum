/* lrg-backdrop.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBackdrop - procedural surroundings: a sky at a time of day over a
 * forest edge, a meadow, mountains, a city, a pond, or a photo studio, as
 * an equirectangular #LrgHdrImage and with the sun that belongs to it.
 *
 * A finished scene needs something to stand in: it is what the light
 * comes from and what glossy things reflect.  A backdrop makes that from
 * a few settings and a seed instead of a photographed panorama.
 *
 * The sky is the light of the sun scattered once by air and haze, with an
 * estimate for the light scattered more often, so its colours follow from
 * the height of the sun; clouds are marched through a layer of noise and
 * lit by the same sun.  The scenery is lit by both and fades into the
 * same haze.  Distances are metres with the eye 1.7 m above the ground.
 *
 * Everything is headless and repeatable: the same settings and size give
 * the same image whatever the number of threads.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-hdr-image.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-light-component.h"
#include "lrg-environment.h"

G_BEGIN_DECLS

/**
 * LrgBackdropSky:
 * @LRG_BACKDROP_SKY_CLEAR: a blue sky with a few thin high clouds
 * @LRG_BACKDROP_SKY_CLOUDY: separate heaps of cloud; the sun stands free
 * @LRG_BACKDROP_SKY_OVERCAST: a closed grey sheet; no sun, no shadows
 * @LRG_BACKDROP_SKY_SUNSET: a low evening sun under broken cloud
 *
 * The weather of an #LrgBackdrop.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_BACKDROP_SKY_CLEAR,
	LRG_BACKDROP_SKY_CLOUDY,
	LRG_BACKDROP_SKY_OVERCAST,
	LRG_BACKDROP_SKY_SUNSET
} LrgBackdropSky;

LRG_AVAILABLE_IN_ALL
GType lrg_backdrop_sky_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BACKDROP_SKY (lrg_backdrop_sky_get_type ())

/**
 * LrgBackdropScenery:
 * @LRG_BACKDROP_SCENERY_NONE: bare ground to the horizon
 * @LRG_BACKDROP_SCENERY_FOREST: a clearing at the edge of a mixed forest
 * @LRG_BACKDROP_SCENERY_MEADOW: grass with flowers, hedges and low hills
 * @LRG_BACKDROP_SCENERY_MOUNTAINS: a valley between snow-capped mountains
 * @LRG_BACKDROP_SCENERY_CITY: a square among the blocks of a city; windows
 *   are lit when it gets dark
 * @LRG_BACKDROP_SCENERY_WATERSIDE: a pond, seen from the water next to its
 *   bank: reeds and grass behind (+Z), trees on the far side
 * @LRG_BACKDROP_SCENERY_STUDIO: a dim photo studio with softboxes; the sky
 *   and the time do not matter
 *
 * What stands around the viewer of an #LrgBackdrop.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_BACKDROP_SCENERY_NONE,
	LRG_BACKDROP_SCENERY_FOREST,
	LRG_BACKDROP_SCENERY_MEADOW,
	LRG_BACKDROP_SCENERY_MOUNTAINS,
	LRG_BACKDROP_SCENERY_CITY,
	LRG_BACKDROP_SCENERY_WATERSIDE,
	LRG_BACKDROP_SCENERY_STUDIO
} LrgBackdropScenery;

LRG_AVAILABLE_IN_ALL
GType lrg_backdrop_scenery_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BACKDROP_SCENERY (lrg_backdrop_scenery_get_type ())

/**
 * LRG_BACKDROP_AUTO:
 *
 * The value of #LrgBackdrop:time-of-day and #LrgBackdrop:cloud-cover that
 * leaves the choice to the sky.
 *
 * Since: 0.34
 */
#define LRG_BACKDROP_AUTO (-1.0f)

#define LRG_TYPE_BACKDROP (lrg_backdrop_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBackdrop, lrg_backdrop, LRG, BACKDROP, GObject)

/**
 * lrg_backdrop_new:
 * @sky: the weather
 * @scenery: what stands around
 *
 * Returns: (transfer full): a new backdrop
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBackdrop * lrg_backdrop_new (LrgBackdropSky     sky,
                                LrgBackdropScenery scenery);

/**
 * lrg_backdrop_get_sky:
 * @self: an #LrgBackdrop
 *
 * Returns: the weather
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBackdropSky lrg_backdrop_get_sky (LrgBackdrop *self);

/**
 * lrg_backdrop_set_sky:
 * @self: an #LrgBackdrop
 * @sky: the weather
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_sky (LrgBackdrop    *self,
                           LrgBackdropSky  sky);

/**
 * lrg_backdrop_get_scenery:
 * @self: an #LrgBackdrop
 *
 * Returns: what stands around
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBackdropScenery lrg_backdrop_get_scenery (LrgBackdrop *self);

/**
 * lrg_backdrop_set_scenery:
 * @self: an #LrgBackdrop
 * @scenery: what stands around
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_scenery (LrgBackdrop        *self,
                               LrgBackdropScenery  scenery);

/**
 * lrg_backdrop_get_seed:
 * @self: an #LrgBackdrop
 *
 * Returns: the seed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_backdrop_get_seed (LrgBackdrop *self);

/**
 * lrg_backdrop_set_seed:
 * @self: an #LrgBackdrop
 * @seed: any number; it decides every cloud, tree and window
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_seed (LrgBackdrop *self,
                            guint        seed);

/**
 * lrg_backdrop_get_time_of_day:
 * @self: an #LrgBackdrop
 *
 * Returns: the hour, or %LRG_BACKDROP_AUTO
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_time_of_day (LrgBackdrop *self);

/**
 * lrg_backdrop_set_time_of_day:
 * @self: an #LrgBackdrop
 * @hour: solar time, 0 .. 24, or %LRG_BACKDROP_AUTO: 10, or for
 *   %LRG_BACKDROP_SKY_SUNSET when the sun stands 4 degrees high
 *
 * Places the sun on the path of an early summer day at
 * #LrgBackdrop:latitude: it rises near +X, stands highest over +Z (behind
 * a camera that looks down -Z) and sets near -X.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_time_of_day (LrgBackdrop *self,
                                   gfloat       hour);

/**
 * lrg_backdrop_get_latitude:
 * @self: an #LrgBackdrop
 *
 * Returns: the latitude in degrees (45)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_latitude (LrgBackdrop *self);

/**
 * lrg_backdrop_set_latitude:
 * @self: an #LrgBackdrop
 * @degrees: -66 .. 66, north positive; the sun climbs higher near 0
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_latitude (LrgBackdrop *self,
                                gfloat       degrees);

/**
 * lrg_backdrop_get_sun_heading:
 * @self: an #LrgBackdrop
 *
 * Returns: the turn of the sun's path in degrees (0)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_sun_heading (LrgBackdrop *self);

/**
 * lrg_backdrop_set_sun_heading:
 * @self: an #LrgBackdrop
 * @degrees: turns the sun's path about +Y (counter-clockwise seen from
 *   above) without the scenery; in a studio it turns the softboxes.  To
 *   turn everything use lrg_environment_set_rotation()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_sun_heading (LrgBackdrop *self,
                                   gfloat       degrees);

/**
 * lrg_backdrop_get_cloud_cover:
 * @self: an #LrgBackdrop
 *
 * Returns: the share of the sky under cloud, or %LRG_BACKDROP_AUTO
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_cloud_cover (LrgBackdrop *self);

/**
 * lrg_backdrop_set_cloud_cover:
 * @self: an #LrgBackdrop
 * @cover: 0 .. 1, or %LRG_BACKDROP_AUTO for what suits the sky.  An
 *   overcast sky is closed whatever this says
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_cloud_cover (LrgBackdrop *self,
                                   gfloat       cover);

/**
 * lrg_backdrop_get_haze:
 * @self: an #LrgBackdrop
 *
 * Returns: the haze (0.3)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_haze (LrgBackdrop *self);

/**
 * lrg_backdrop_set_haze:
 * @self: an #LrgBackdrop
 * @haze: 0 (mountain air) .. 1 (fog on the horizon): whitens the sky near
 *   the sun and the horizon and hides distant scenery
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_haze (LrgBackdrop *self,
                            gfloat       haze);

/**
 * lrg_backdrop_get_snow:
 * @self: an #LrgBackdrop
 *
 * Returns: the snow (0)
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_snow (LrgBackdrop *self);

/**
 * lrg_backdrop_set_snow:
 * @self: an #LrgBackdrop
 * @snow: 0 (none) .. 1 (all white): it lies in patches first, and comes down the slopes of
 *   mountains.  A city and a studio have none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_snow (LrgBackdrop *self,
                            gfloat       snow);

/**
 * lrg_backdrop_get_exposure:
 * @self: an #LrgBackdrop
 *
 * Returns: the exposure compensation in stops (0)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_backdrop_get_exposure (LrgBackdrop *self);

/**
 * lrg_backdrop_set_exposure:
 * @self: an #LrgBackdrop
 * @ev: stops the image and the sun are brightened by
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_exposure (LrgBackdrop *self,
                                gfloat       ev);

/**
 * lrg_backdrop_get_auto_exposure:
 * @self: an #LrgBackdrop
 *
 * Returns: whether the brightness is evened out over the day (%TRUE)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_backdrop_get_auto_exposure (LrgBackdrop *self);

/**
 * lrg_backdrop_set_auto_exposure:
 * @self: an #LrgBackdrop
 * @auto_exposure: whether to brighten dim hours most of the way back to
 *   the light of noon, as a camera would.  Off, a sunset is as much darker
 *   than noon as in nature, and a night is black
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_auto_exposure (LrgBackdrop *self,
                                     gboolean     auto_exposure);

/**
 * lrg_backdrop_get_include_sun:
 * @self: an #LrgBackdrop
 *
 * Returns: whether the image holds the sun's full light (%FALSE)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_backdrop_get_include_sun (LrgBackdrop *self);

/**
 * lrg_backdrop_set_include_sun:
 * @self: an #LrgBackdrop
 * @include_sun: whether the sun's disc in the image is as bright as the
 *   sun
 *
 * %FALSE draws a disc that is bright but adds no light worth mentioning:
 * the right thing together with a directional light set up by
 * lrg_backdrop_get_sun_light(), which casts shadows.  %TRUE puts all the
 * light into the image, for a renderer that has only the image.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_include_sun (LrgBackdrop *self,
                                   gboolean     include_sun);

/**
 * lrg_backdrop_get_samples:
 * @self: an #LrgBackdrop
 *
 * Returns: the samples of the scenery per pixel along each axis (2)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_backdrop_get_samples (LrgBackdrop *self);

/**
 * lrg_backdrop_set_samples:
 * @self: an #LrgBackdrop
 * @samples: 1 .. 8: smoother edges for more time
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_set_samples (LrgBackdrop *self,
                               guint        samples);

/**
 * lrg_backdrop_get_sun_direction:
 * @self: an #LrgBackdrop
 * @out_direction: (out caller-allocates) (array fixed-size=3): unit
 *   direction from the ground to the sun (to the key softbox of a studio)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_get_sun_direction (LrgBackdrop *self,
                                     gfloat      *out_direction);

/**
 * lrg_backdrop_get_sun_color:
 * @self: an #LrgBackdrop
 * @out_rgb: (out caller-allocates) (array fixed-size=3): linear colour of
 *   the direct sunlight
 *
 * The radiance a white matte surface facing the sun gains from it, in the
 * units of the image, which is what the engine's lit shader calls the
 * light's colour.  Zero under an overcast sky, in a studio and when the
 * sun is down.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_get_sun_color (LrgBackdrop *self,
                                 gfloat      *out_rgb);

/**
 * lrg_backdrop_get_sun_light:
 * @self: an #LrgBackdrop
 * @out_light: (out caller-allocates): a light description
 *
 * The sun as a shadow-casting directional light, for
 * lrg_world3d_renderer_sync_lights() or lrg_light_set_add_light_desc().
 * @out_light is initialised first; it is disabled when there is no direct
 * sunlight.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_get_sun_light (LrgBackdrop    *self,
                                 LrgLight3DDesc *out_light);

/**
 * lrg_backdrop_apply_to_light:
 * @self: an #LrgBackdrop
 * @light: the light component that stands for the sun
 *
 * Makes @light a directional light with the sun's colour and intensity
 * (0 when there is no direct sunlight) and turns its entity, when it has
 * one, so that it shines from the sun.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_backdrop_apply_to_light (LrgBackdrop       *self,
                                  LrgLightComponent *light);

/**
 * lrg_backdrop_render:
 * @self: an #LrgBackdrop
 * @width: width of the panorama, 16 .. 8192; the height is half of it
 *
 * Renders the panorama in the mapping of lrg_hdr_image_direction_to_uv().
 * 1024 is enough for lighting, 4096 for a sharp background.
 *
 * Returns: (transfer full) (nullable): the linear image, or %NULL when
 *   @width is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgHdrImage * lrg_backdrop_render (LrgBackdrop *self,
                                   guint        width);

/**
 * lrg_backdrop_create_environment:
 * @self: an #LrgBackdrop
 * @width: width of the panorama, see lrg_backdrop_render()
 *
 * Renders the panorama into a new environment that shows it as the sky and
 * lights with it.  The flat ambient colour is its average.
 *
 * Returns: (transfer full) (nullable): the environment, or %NULL when
 *   @width is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEnvironment * lrg_backdrop_create_environment (LrgBackdrop *self,
                                                  guint        width);

/**
 * lrg_backdrop_new_from_data:
 * @data: YAML text: property names and values, such as "scenery: forest"
 * @length: its length, or -1 when it ends with a 0
 * @error: (nullable): return location for a #GError
 *
 * Reads a backdrop.  Unknown names and values out of range are errors.
 *
 * Returns: (transfer full) (nullable): the backdrop, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBackdrop * lrg_backdrop_new_from_data (const gchar  *data,
                                          gssize        length,
                                          GError      **error);

/**
 * lrg_backdrop_new_from_file:
 * @path: a `.backdrop.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Reads a backdrop.  The environment of a level can name such a file as its
 * sky image (`source: equirect`, `path: noon.backdrop.yaml`), and
 * lrg_environment_load_sources() paints it.
 *
 * Returns: (transfer full) (nullable): the backdrop, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBackdrop * lrg_backdrop_new_from_file (const gchar  *path,
                                          GError      **error);

/**
 * lrg_backdrop_save_to_file:
 * @self: an #LrgBackdrop
 * @path: the file to write
 * @error: (nullable): return location for a #GError
 *
 * Writes the properties that differ from their defaults.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_backdrop_save_to_file (LrgBackdrop  *self,
                                    const gchar  *path,
                                    GError      **error);

G_END_DECLS
