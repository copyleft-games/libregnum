/* lrg-water-surface.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWaterSurface - a shaded water surface: Gerstner waves displacing
 * a grid in the vertex shader, per-pixel wave normals, a Fresnel blend
 * of reflection and refraction, a sun glint, shoreline foam from a
 * per-vertex shore factor and crest foam. With a captured copy of the
 * frame drawn so far (lrg_water_surface_capture_scene()) the
 * reflection is screen space (the reflected ray's point at a fixed
 * distance, projected and sampled; the sky colours where it leaves the
 * screen or lands below the water) and the refraction samples the
 * frame through the wave normals; without one the water blends over
 * the frame with its own colours. Lit and fogged by the bound
 * #LrgLightSet. lrg_water_surface_evaluate() is the vertex shader's
 * wave sum on the CPU (for floating objects and tests).
 *
 * Everything below "Realistic water" is opt-in: more waves, reflection of
 * the environment cubemap with a roughness, fine ripples from a generated
 * texture, absorption by the depth of the water, and marched screen-space
 * reflections. While all of it is off the surface draws with the same
 * shader as before; the first option turned on selects a second one.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/* defined in lighting/lrg-environment.h, which includes this module */
typedef struct _LrgEnvironment LrgEnvironment;

/**
 * LRG_WATER_SURFACE_MAX_WAVES:
 *
 * The most Gerstner waves lrg_water_surface_set_wave() sets.
 */
#define LRG_WATER_SURFACE_MAX_WAVES (4)

/**
 * LRG_WATER_SURFACE_MAX_EXTRA_WAVES:
 *
 * The most waves lrg_water_surface_set_extra_waves() adds to them.
 *
 * Since: 0.34
 */
#define LRG_WATER_SURFACE_MAX_EXTRA_WAVES (28)

/**
 * LRG_WATER_SURFACE_MAX_HOLES:
 *
 * How many holes lrg_water_surface_set_holes() takes.
 *
 * Since: 0.36
 */
#define LRG_WATER_SURFACE_MAX_HOLES (8)

/**
 * LrgWaterReflection:
 * @LRG_WATER_REFLECTION_SIMPLE: one look into the captured frame, a fixed
 *   distance along the reflected ray (lrg_water_surface_set_optics()),
 *   faded out toward the sides of the screen
 * @LRG_WATER_REFLECTION_MARCHED: the reflected ray is followed through the
 *   captured depth until it meets what it reflects, up to the optics'
 *   reflect distance; rays that meet nothing take the sky (or the
 *   environment). Past the left and right side the frame goes on
 *   mirrored and fades out, so there is no band at the sides. Without a readable
 *   depth buffer it is one look like @LRG_WATER_REFLECTION_SIMPLE, with
 *   the frame mirrored at the sides instead of faded
 *
 * How a water surface reflects the captured frame.
 *
 * Since: 0.34
 */
typedef enum
{
    LRG_WATER_REFLECTION_SIMPLE,
    LRG_WATER_REFLECTION_MARCHED
} LrgWaterReflection;

LRG_AVAILABLE_IN_ALL
GType lrg_water_reflection_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WATER_REFLECTION (lrg_water_reflection_get_type ())

/**
 * LRG_WATER_SURFACE_MAX_PATCH_VERTICES:
 *
 * The most vertices one grid patch may have (16-bit indices).
 */
#define LRG_WATER_SURFACE_MAX_PATCH_VERTICES (65535)

/**
 * LrgWaterWave:
 * @direction: the travel direction on the XZ plane (normalised when set)
 * @amplitude: the crest height in world units (>= 0)
 * @wavelength: crest to crest in world units (> 0)
 * @speed: the phase speed in world units per second
 * @steepness: 0 (sine swell) .. 1 (sharp crests); shared out so the
 *   sum never loops over itself
 *
 * One Gerstner wave.
 */
typedef struct
{
    gfloat direction[2];
    gfloat amplitude;
    gfloat wavelength;
    gfloat speed;
    gfloat steepness;
} LrgWaterWave;

/**
 * LrgWaterFoamFunc:
 * @x: draw-space X of a grid vertex
 * @z: draw-space Z
 * @user_data: the data given with the function
 *
 * Returns: the shore factor at the vertex: 0 open water .. 1 at the shore
 */
typedef gfloat (*LrgWaterFoamFunc) (gfloat   x,
                                    gfloat   z,
                                    gpointer user_data);

#define LRG_TYPE_WATER_SURFACE (lrg_water_surface_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWaterSurface, lrg_water_surface, LRG, WATER_SURFACE, GObject)

/**
 * lrg_water_surface_new:
 *
 * Creates a surface with three gentle default waves (0.12, 0.07 and
 * 0.04 high), lake colours, a pale sky and no geometry.
 *
 * Returns: (transfer full): a new #LrgWaterSurface
 */
LRG_AVAILABLE_IN_ALL
LrgWaterSurface *
lrg_water_surface_new (void);

/**
 * lrg_water_surface_set_wave:
 * @self: an #LrgWaterSurface
 * @index: the wave, 0 .. %LRG_WATER_SURFACE_MAX_WAVES - 1
 * @wave: the wave
 *
 * Sets one wave (the count grows to include it). Invalid values are
 * clamped: a zero direction becomes +X, the wavelength at least 0.01.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_wave (LrgWaterSurface    *self,
                            guint               index,
                            const LrgWaterWave *wave);

/**
 * lrg_water_surface_get_wave:
 * @self: an #LrgWaterSurface
 * @index: the wave
 * @out_wave: (out caller-allocates): the wave
 *
 * Returns: %TRUE when @index is below the wave count
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_get_wave (LrgWaterSurface *self,
                            guint            index,
                            LrgWaterWave    *out_wave);

/**
 * lrg_water_surface_set_wave_count:
 * @self: an #LrgWaterSurface
 * @count: 0 (a flat mirror) .. %LRG_WATER_SURFACE_MAX_WAVES
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_wave_count (LrgWaterSurface *self,
                                  guint            count);

/**
 * lrg_water_surface_get_wave_count:
 * @self: an #LrgWaterSurface
 *
 * Returns: the number of summed waves
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_water_surface_get_wave_count (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_wave_scale:
 * @self: an #LrgWaterSurface
 * @scale: multiplies every amplitude (0 = flat), for calm dungeon pools
 *   or stormy weather
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_wave_scale (LrgWaterSurface *self,
                                  gfloat           scale);

/**
 * lrg_water_surface_get_wave_scale:
 * @self: an #LrgWaterSurface
 *
 * Returns: what lrg_water_surface_set_wave_scale() set, 1 at first
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_water_surface_get_wave_scale (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_origin:
 * @self: an #LrgWaterSurface
 * @x: placement X of the draw-space origin
 * @z: placement Z of the draw-space origin
 *
 * The waves run on draw position + origin, so a floating origin that
 * moves the draw space keeps the waves in place.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_origin (LrgWaterSurface *self,
                              gdouble          x,
                              gdouble          z);

/**
 * lrg_water_surface_evaluate:
 * @self: an #LrgWaterSurface
 * @x: draw-space X on the rest plane
 * @z: draw-space Z
 * @time: seconds
 * @out_offset: (out caller-allocates) (array fixed-size=3) (optional):
 *   the displacement of the rest point (y is the height above the plane)
 * @out_normal: (out caller-allocates) (array fixed-size=3) (optional):
 *   the unit surface normal
 *
 * The wave sum the vertex shader applies (Gerstner: horizontal pull
 * towards the crests, sine height), with the wave scale.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_evaluate (LrgWaterSurface *self,
                            gfloat           x,
                            gfloat           z,
                            gfloat           time,
                            gfloat          *out_offset,
                            gfloat          *out_normal);

/**
 * lrg_water_surface_get_max_height:
 * @self: an #LrgWaterSurface
 *
 * Returns: the highest a crest can rise above the rest plane (the sum
 *   of the scaled amplitudes)
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_water_surface_get_max_height (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_colors:
 * @self: an #LrgWaterSurface
 * @shallow: the water's colour where it is shallow (near the shore)
 * @deep: its colour in open water
 * @foam: the foam colour
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_colors (LrgWaterSurface *self,
                              const GrlColor  *shallow,
                              const GrlColor  *deep,
                              const GrlColor  *foam);

/**
 * lrg_water_surface_set_sky:
 * @self: an #LrgWaterSurface
 * @horizon: the sky colour the surface reflects at grazing angles
 * @zenith: the colour it reflects looking straight up
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_sky (LrgWaterSurface *self,
                           const GrlColor  *horizon,
                           const GrlColor  *zenith);

/**
 * lrg_water_surface_set_sun:
 * @self: an #LrgWaterSurface
 * @direction: (array fixed-size=3): the direction the sunlight travels
 *   (pointing down for a sun above the horizon)
 * @color: the glint colour (black for none, e.g. at night)
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_sun (LrgWaterSurface *self,
                           const gfloat    *direction,
                           const GrlColor  *color);

/**
 * lrg_water_surface_set_optics:
 * @self: an #LrgWaterSurface
 * @transparency: 0 opaque .. 1 clear, the share of the frame seen
 *   through flat water without a captured scene
 * @reflection: 0 .. 1, how much of the captured scene the reflection shows
 * @refraction: the shift of the refracted frame in screen units per
 *   unit of normal tilt (0 = none)
 * @reflect_distance: how far along the reflected ray the screen-space
 *   reflection looks (world units)
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_optics (LrgWaterSurface *self,
                              gfloat           transparency,
                              gfloat           reflection,
                              gfloat           refraction,
                              gfloat           reflect_distance);

/**
 * lrg_water_surface_clear:
 * @self: an #LrgWaterSurface
 *
 * Removes every patch (and frees their GPU meshes when a context lives).
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_clear (LrgWaterSurface *self);

/**
 * lrg_water_surface_add_grid:
 * @self: an #LrgWaterSurface
 * @x0: draw-space X of one corner
 * @z0: draw-space Z of that corner
 * @x1: X of the opposite corner
 * @z1: Z of the opposite corner
 * @y: the rest plane's height
 * @columns: grid cells along X (>= 1)
 * @rows: grid cells along Z (>= 1)
 * @foam_func: (scope call) (closure user_data) (nullable): the shore factor per vertex, or %NULL for 0
 * @user_data: data for @foam_func
 * @error: return location for a #GError
 *
 * Adds one rectangular patch of (@columns + 1) x (@rows + 1) vertices
 * (at most %LRG_WATER_SURFACE_MAX_PATCH_VERTICES), facing up.
 *
 * Returns: %TRUE when the patch was added
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_add_grid (LrgWaterSurface   *self,
                            gfloat             x0,
                            gfloat             z0,
                            gfloat             x1,
                            gfloat             z1,
                            gfloat             y,
                            guint              columns,
                            guint              rows,
                            LrgWaterFoamFunc   foam_func,
                            gpointer           user_data,
                            GError           **error);

/**
 * lrg_water_surface_add_heightfield:
 * @self: an #LrgWaterSurface
 * @x0: draw-space X of one corner
 * @z0: draw-space Z of that corner
 * @x1: X of the opposite corner
 * @z1: Z of the opposite corner
 * @columns: grid cells along X (>= 1)
 * @rows: grid cells along Z (>= 1)
 * @heights: (array): the rest height of each of the (@columns + 1) x
 *   (@rows + 1) vertices, row by row from (@x0, @z0)
 * @cells: (array) (nullable): @columns x @rows flags, non-zero for the
 *   cells that hold water; %NULL for all
 * @foam_func: (scope call) (closure user_data) (nullable): the shore factor per vertex, or %NULL for 0
 * @user_data: data for @foam_func
 * @error: return location for a #GError
 *
 * Adds a patch like lrg_water_surface_add_grid() whose rest surface
 * follows @heights (a stream running down a valley) and that draws only
 * its wet cells.  The waves ride on each vertex's own height.  Refused
 * (%G_IO_ERROR_INVALID_ARGUMENT) with a non-finite height or no wet cell.
 *
 * Returns: %TRUE when the patch was added
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_add_heightfield (LrgWaterSurface   *self,
                                   gfloat             x0,
                                   gfloat             z0,
                                   gfloat             x1,
                                   gfloat             z1,
                                   guint              columns,
                                   guint              rows,
                                   const gfloat      *heights,
                                   const guint8      *cells,
                                   LrgWaterFoamFunc   foam_func,
                                   gpointer           user_data,
                                   GError           **error);

/**
 * lrg_water_surface_get_patch_count:
 * @self: an #LrgWaterSurface
 *
 * Returns: the number of patches
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_water_surface_get_patch_count (LrgWaterSurface *self);

/**
 * lrg_water_surface_get_vertex_count:
 * @self: an #LrgWaterSurface
 *
 * Returns: the vertices of every patch
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_water_surface_get_vertex_count (LrgWaterSurface *self);

/**
 * lrg_water_surface_get_triangle_count:
 * @self: an #LrgWaterSurface
 *
 * Returns: the triangles of every patch
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_water_surface_get_triangle_count (LrgWaterSurface *self);

/**
 * lrg_water_surface_get_patch_foam:
 * @self: an #LrgWaterSurface
 * @patch: the patch
 * @n_values: (out) (optional): the number of values (one per vertex)
 *
 * Returns: (array length=n_values) (transfer none) (nullable): the
 *   patch's shore factors, row by row, or %NULL past the last patch
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_water_surface_get_patch_foam (LrgWaterSurface *self,
                                  guint            patch,
                                  guint           *n_values);

/**
 * lrg_water_surface_capture_scene:
 * @self: an #LrgWaterSurface
 *
 * Copies the colour of the framebuffer being drawn (the screen or the
 * active render texture) into the surface's own texture, for the next
 * lrg_water_surface_draw(): call it after the opaque world and before
 * the water. Flushes rlgl's batch first. Needs GL 3.3.
 *
 * Returns: %TRUE when the frame was captured
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_capture_scene (LrgWaterSurface *self);

/**
 * lrg_water_surface_drop_scene:
 * @self: an #LrgWaterSurface
 *
 * Forgets the captured frame: the next draw blends instead.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_drop_scene (LrgWaterSurface *self);

/**
 * lrg_water_surface_draw:
 * @self: an #LrgWaterSurface
 * @eye: (array fixed-size=3): the camera in draw space
 * @time: seconds (for the waves and foam)
 *
 * Uploads new patches, then draws them (two-sided, depth tested, not
 * writing depth) with the water shader. Needs a GL context in 3D mode;
 * returns %FALSE (drawing nothing) when the shader is unavailable.
 *
 * Returns: %TRUE when the water was drawn with the shader
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_draw (LrgWaterSurface *self,
                        const gfloat    *eye,
                        gfloat           time);

/**
 * lrg_water_surface_release_gpu:
 * @self: an #LrgWaterSurface
 *
 * Frees the meshes, the shader and the scene copy while the context
 * lives; the patches stay and upload again on the next draw.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_release_gpu (LrgWaterSurface *self);

/* --- Realistic water (opt-in) --- */

/**
 * lrg_water_surface_set_extra_waves:
 * @self: an #LrgWaterSurface
 * @waves: (array length=n_waves) (nullable): the waves, clamped like
 *   lrg_water_surface_set_wave()'s
 * @n_waves: how many, 0 .. %LRG_WATER_SURFACE_MAX_EXTRA_WAVES (more are
 *   ignored); 0 removes them
 *
 * Adds waves beyond the first four. They displace the grid, move
 * lrg_water_surface_evaluate() and count in
 * lrg_water_surface_get_max_height() like the others; the wave scale
 * applies and the steepness is shared out over all of them. A wave
 * shorter than two grid cells moves no vertex correctly: keep those small
 * or leave them to lrg_water_surface_set_ripples().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_extra_waves (LrgWaterSurface    *self,
                                   const LrgWaterWave *waves,
                                   guint               n_waves);

/**
 * lrg_water_surface_get_n_extra_waves:
 * @self: an #LrgWaterSurface
 *
 * Returns: the number of extra waves (0 by default)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_water_surface_get_n_extra_waves (LrgWaterSurface *self);

/**
 * lrg_water_surface_get_extra_wave:
 * @self: an #LrgWaterSurface
 * @index: the extra wave
 * @out_wave: (out caller-allocates): the wave
 *
 * Returns: %TRUE when @index is below the extra wave count
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_get_extra_wave (LrgWaterSurface *self,
                                  guint            index,
                                  LrgWaterWave    *out_wave);

/**
 * lrg_water_surface_generate_waves:
 * @self: an #LrgWaterSurface
 * @seed: the same seed gives the same waves
 * @n_waves: how many, 1 .. 4 + %LRG_WATER_SURFACE_MAX_EXTRA_WAVES
 * @wind_x: the wind's direction, X
 * @wind_z: the wind's direction, Z
 * @spread: how far wave directions stray from the wind, 0 (all along it)
 *   .. 1 (up to 90 degrees)
 * @min_wavelength: the shortest wave in world units (> 0)
 * @max_wavelength: the longest wave
 * @height: the sum of all amplitudes in world units
 *   (lrg_water_surface_get_max_height()); the usual crest is about a
 *   third of it
 * @steepness: 0 (sine swell) .. 1 (sharp crests)
 *
 * Replaces every wave (the first four and the extra ones) with a random
 * wind sea: wavelengths spread evenly over the octaves between the two
 * limits, amplitudes proportional to them, and each wave travelling at
 * its deep water speed, sqrt (g L / 2 pi) with one unit a metre.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_generate_waves (LrgWaterSurface *self,
                                  guint32          seed,
                                  guint            n_waves,
                                  gfloat           wind_x,
                                  gfloat           wind_z,
                                  gfloat           spread,
                                  gfloat           min_wavelength,
                                  gfloat           max_wavelength,
                                  gfloat           height,
                                  gfloat           steepness);

/**
 * lrg_water_surface_set_environment:
 * @self: an #LrgWaterSurface
 * @environment: (nullable): the environment to reflect, or %NULL
 *   (default) for the one of the bound light set
 *   (lrg_light_set_get_environment()), which in a world is the one
 *   #LrgWorld3DRenderer lights the scene with
 *
 * Picks what lrg_water_surface_set_environment_reflection() reflects.
 * It must be baked (lrg_environment_bake(); the renderer does it for its
 * own).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_environment (LrgWaterSurface *self,
                                   LrgEnvironment  *environment);

/**
 * lrg_water_surface_get_environment:
 * @self: an #LrgWaterSurface
 *
 * Returns: (transfer none) (nullable): the surface's own environment
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEnvironment *
lrg_water_surface_get_environment (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_environment_reflection:
 * @self: an #LrgWaterSurface
 * @amount: 0 (default) reflects the two colours of
 *   lrg_water_surface_set_sky(), 1 the environment's cubemap (and its
 *   reflection probes), between them a mix
 *
 * What the water reflects where the captured frame has nothing to show.
 * Without a baked environment the sky colours stay.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_environment_reflection (LrgWaterSurface *self,
                                              gfloat           amount);

/**
 * lrg_water_surface_get_environment_reflection:
 * @self: an #LrgWaterSurface
 *
 * Returns: the share of the environment in the reflection
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_water_surface_get_environment_reflection (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_roughness:
 * @self: an #LrgWaterSurface
 * @roughness: 0 (a mirror, default) .. 1
 *
 * Blurs the reflections and widens the sun's glint. Waves and ripples too
 * small to see add to it with distance, so far water does not sparkle.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_roughness (LrgWaterSurface *self,
                                 gfloat           roughness);

/**
 * lrg_water_surface_get_roughness:
 * @self: an #LrgWaterSurface
 *
 * Returns: the roughness
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_water_surface_get_roughness (LrgWaterSurface *self);

/**
 * lrg_water_surface_set_ripples:
 * @self: an #LrgWaterSurface
 * @strength: the slope of the ripples, 0 (off, default) .. 2; 0.1 is a
 *   calm pond, 0.5 a breeze
 * @size: the world size of one repeat of the ripple texture (> 0); its
 *   ripples are a 24th to a half of that
 * @speed: how fast they drift in world units per second
 *
 * Small-scale ripples: two drifting layers of a generated slope texture
 * (lrg_water_surface_new_ripple_image()) tilt the normals per pixel. They
 * replace the regular fine ripple the surface has by default.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_ripples (LrgWaterSurface *self,
                               gfloat           strength,
                               gfloat           size,
                               gfloat           speed);

/**
 * lrg_water_surface_get_ripples:
 * @self: an #LrgWaterSurface
 * @strength: (out) (optional): the slope
 * @size: (out) (optional): the repeat's world size
 * @speed: (out) (optional): the drift
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_get_ripples (LrgWaterSurface *self,
                               gfloat          *strength,
                               gfloat          *size,
                               gfloat          *speed);

/**
 * lrg_water_surface_new_ripple_image:
 * @size: the side in pixels, 16 .. 1024
 * @seed: the same seed gives the same picture
 *
 * The ripple texture as an image, without a window: a sum of waves that
 * all fit the square, so it repeats without a seam. Red and green are the
 * slopes along X and Z as slope x 0.5 + 0.5, blue is half the squared
 * slope (its average over a mipmap texel tells how rough what was
 * averaged away is).
 *
 * Returns: (transfer full): a @size x @size RGBA8 image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *
lrg_water_surface_new_ripple_image (guint   size,
                                    guint32 seed);

/**
 * lrg_water_surface_set_absorption:
 * @self: an #LrgWaterSurface
 * @red: the share of red light lost per world unit of water, as the
 *   coefficient a of exp (-a x distance) (>= 0)
 * @green: the same for green
 * @blue: the same for blue
 *
 * Colours what is seen through the water by how much water is in front of
 * it: clear at the shore, the water's own colour where it is deep. Clear
 * lake water is about 0.45, 0.09, 0.06 (in metres). It needs the captured
 * frame (lrg_water_surface_capture_scene()) and a readable depth buffer;
 * without either the shore factor decides as before. All 0 (default)
 * turns it off.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_absorption (LrgWaterSurface *self,
                                  gfloat           red,
                                  gfloat           green,
                                  gfloat           blue);

/**
 * lrg_water_surface_get_absorption:
 * @self: an #LrgWaterSurface
 * @red: (out) (optional): red
 * @green: (out) (optional): green
 * @blue: (out) (optional): blue
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_get_absorption (LrgWaterSurface *self,
                                  gfloat          *red,
                                  gfloat          *green,
                                  gfloat          *blue);

/**
 * lrg_water_surface_set_reflection:
 * @self: an #LrgWaterSurface
 * @reflection: how the captured frame is reflected
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_reflection (LrgWaterSurface    *self,
                                  LrgWaterReflection  reflection);

/**
 * lrg_water_surface_get_reflection:
 * @self: an #LrgWaterSurface
 *
 * Returns: how the captured frame is reflected
 *   (%LRG_WATER_REFLECTION_SIMPLE by default)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWaterReflection
lrg_water_surface_get_reflection (LrgWaterSurface *self);

/**
 * lrg_water_surface_has_scene_depth:
 * @self: an #LrgWaterSurface
 *
 * Whether the last lrg_water_surface_capture_scene() could copy the depth
 * buffer too. It tries when absorption or marched reflections are on, and
 * fails on a multisampled window.
 *
 * Returns: %TRUE when the depth was captured
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_has_scene_depth (LrgWaterSurface *self);

/**
 * lrg_water_surface_draw_depth:
 * @self: an #LrgWaterSurface
 * @time: seconds, the same as lrg_water_surface_draw()'s
 *
 * Writes the waves into the depth buffer and nothing into the colour
 * (lrg_water_surface_draw() does the opposite). Effects that read the
 * depth of the finished frame, such as #LrgDepthOfField, then see the
 * water and not its bed. #LrgWaterComponent does this by itself when the
 * renderer asks; a #LrgWorld3DRenderer::draw-depth handler does it for a
 * surface drawn by hand.
 *
 * Returns: %TRUE when the depth was drawn
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_water_surface_draw_depth (LrgWaterSurface *self,
                              gfloat           time);

/**
 * lrg_water_surface_set_body:
 * @self: an #LrgWaterSurface
 * @triangles: (array length=n_floats) (nullable): x, y, z of the corners,
 *   counter-clockwise from outside; %NULL for none
 * @n_floats: nine for each triangle
 *
 * Makes a body of the liquid under the moving mesh
 * (lrg_water_surface_set_moving_mesh(), which is its top): these are its sides
 * and where it touches a ceiling.  What rests on something opaque may be left
 * out.  Then it is seen from all sides, through a glass wall, from below, with
 * air in it: what lies behind is absorbed
 * (lrg_water_surface_set_absorption()) by as many metres of liquid as there are
 * before it, instead of all from the surface to the ground.  Only with
 * lrg_water_surface_capture_scene().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_water_surface_set_body (LrgWaterSurface *self,
                                 const gfloat    *triangles,
                                 gsize            n_floats);

/**
 * lrg_water_surface_set_holes:
 * @self: an #LrgWaterSurface
 * @holes: (array) (nullable): for each upright round one x, z, radius, bottom, top
 * @n_holes: at most %LRG_WATER_SURFACE_MAX_HOLES
 *
 * Leaves out what is not liquid: the air in a diving bell.  A hole ends at the
 * surface or below it; no surface is drawn in it, nor a little over its top.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_water_surface_set_holes (LrgWaterSurface *self,
                                  const gfloat    *holes,
                                  guint            n_holes);

/**
 * lrg_water_surface_set_moving_mesh:
 * @self: an #LrgWaterSurface
 * @positions: (array length=n_floats) (nullable): draw-space points, 3 floats
 *   each, %NULL for no mesh
 * @n_floats: floats in @positions
 * @slopes: (nullable): how the surface tilts at each point, dy/dx and dy/dz, 2
 *   floats each, or %NULL for level
 * @foam: (nullable): 0 to 1 at each point, like the shore factor of a patch,
 *   or %NULL for none
 * @indices: (array length=n_indices): triangles facing up
 * @n_indices: numbers in @indices
 *
 * Water of any shape that changes from frame to frame, drawn with the patches
 * and like them.  Each call replaces the mesh of the last one.  The numbers
 * are copied; the graphics card gets them at the next draw.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_water_surface_set_moving_mesh (LrgWaterSurface *self,
                                   const gfloat    *positions,
                                   gsize            n_floats,
                                   const gfloat    *slopes,
                                   const gfloat    *foam,
                                   const guint32   *indices,
                                   gsize            n_indices);

G_END_DECLS
