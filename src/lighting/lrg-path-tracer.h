/* lrg-path-tracer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer - photoreal still images on the CPU.
 *
 * Give it an LrgWorld3D, or meshes, instances, materials and lights one by
 * one, and a camera; it follows light paths through the scene and returns
 * a linear HDR picture.  No window and no GPU are needed.
 *
 *  - Surfaces are LrgMaterial: metallic-roughness GGX with maps and vertex
 *    colours, normal maps, emission, cutout and blended alpha,
 *    translucency, glass with absorption, clear coat and sheen.
 *  - Light comes from directional, point and spot lights with a size, from
 *    area lights and glowing meshes, and from an LrgEnvironment.
 *  - Geometry is instanced: a feather stored once can be placed a hundred
 *    thousand times.
 *  - The camera has a lens (focus distance, f-number, blades) and a
 *    shutter; objects and the camera may move while it is open.
 *  - LrgPathTracerWater adds water with waves.
 *  - Rendering is progressive and tiled over all cores, with progress,
 *    cancellation, sample and time limits.  The result depends on the seed
 *    and never on the number of threads (unless a time limit cuts it).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-camera3d.h"
#include "../graphics/lrg-hdr-canvas.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"
#include "../air/lrg-air-smoke.h"
#include "../flame/lrg-flame.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../cinematic/lrg-camera-shot.h"
#include "../groom/lrg-instance-set.h"
#include "lrg-environment.h"
#include "lrg-path-tracer-water.h"

G_BEGIN_DECLS

/**
 * LRG_PATH_TRACER_INVALID_ID:
 *
 * Returned instead of a mesh or instance number on failure.
 *
 * Since: 0.34
 */
#define LRG_PATH_TRACER_INVALID_ID (G_MAXUINT)

/**
 * LrgPathTracerOutput:
 * @LRG_PATH_TRACER_OUTPUT_COLOR: the picture, denoised when
 *   #LrgPathTracerSettings:denoise is set (linear RGB, alpha = coverage)
 * @LRG_PATH_TRACER_OUTPUT_RAW: the picture before the denoiser
 * @LRG_PATH_TRACER_OUTPUT_ALBEDO: the colour of the first matt surface
 *   (seen through mirrors and glass)
 * @LRG_PATH_TRACER_OUTPUT_NORMAL: its world normal, -1 .. 1 per channel
 * @LRG_PATH_TRACER_OUTPUT_DEPTH: the distance to the first surface along
 *   the view axis in every channel; 0 where there is none
 *
 * The pictures a render leaves behind.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PATH_TRACER_OUTPUT_COLOR,
	LRG_PATH_TRACER_OUTPUT_RAW,
	LRG_PATH_TRACER_OUTPUT_ALBEDO,
	LRG_PATH_TRACER_OUTPUT_NORMAL,
	LRG_PATH_TRACER_OUTPUT_DEPTH
} LrgPathTracerOutput;

LRG_AVAILABLE_IN_ALL
GType lrg_path_tracer_output_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATH_TRACER_OUTPUT (lrg_path_tracer_output_get_type ())

/**
 * LrgPathTracerDenoiser:
 * @LRG_PATH_TRACER_DENOISER_FAST: a wavelet filter steered by surfaces and
 *   noise: quick, made for few samples; it softens fine detail
 * @LRG_PATH_TRACER_DENOISER_FINE: compares whole neighbourhoods in two
 *   halves of the samples and only averages what is alike beyond the
 *   noise: keeps detail, and smooths grain where surfaces say little, as on
 *   far water.  Some seconds for a large picture
 *
 * How #LrgPathTracerSettings:denoise removes noise.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PATH_TRACER_DENOISER_FAST,
	LRG_PATH_TRACER_DENOISER_FINE
} LrgPathTracerDenoiser;

LRG_AVAILABLE_IN_ALL
GType lrg_path_tracer_denoiser_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATH_TRACER_DENOISER (lrg_path_tracer_denoiser_get_type ())

/**
 * LrgPathTracerVisibility: (type flags)
 * @LRG_PATH_TRACER_VISIBLE_NONE: nowhere
 * @LRG_PATH_TRACER_VISIBLE_CAMERA: seen directly by the camera
 * @LRG_PATH_TRACER_VISIBLE_SHADOW: blocks the light of lights and the sky
 * @LRG_PATH_TRACER_VISIBLE_INDIRECT: seen in reflections, through glass and
 *   by bounced light
 * @LRG_PATH_TRACER_VISIBLE_ALL: everywhere (the default)
 *
 * Which rays meet an instance.
 *
 * Since: 0.34
 */
typedef enum /*< flags >*/
{
	LRG_PATH_TRACER_VISIBLE_NONE     = 0,
	LRG_PATH_TRACER_VISIBLE_CAMERA   = 1 << 0,
	LRG_PATH_TRACER_VISIBLE_SHADOW   = 1 << 1,
	LRG_PATH_TRACER_VISIBLE_INDIRECT = 1 << 2,
	LRG_PATH_TRACER_VISIBLE_ALL      = (1 << 3) - 1
} LrgPathTracerVisibility;

LRG_AVAILABLE_IN_ALL
GType lrg_path_tracer_visibility_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATH_TRACER_VISIBILITY (lrg_path_tracer_visibility_get_type ())

/**
 * LrgPathTracerAreaShape:
 * @LRG_PATH_TRACER_AREA_RECTANGLE: a rectangle in the XZ plane shining
 *   along -Y
 * @LRG_PATH_TRACER_AREA_DISK: an ellipse in the XZ plane shining along -Y
 * @LRG_PATH_TRACER_AREA_SPHERE: an ellipsoid shining outward
 *
 * The shape of an area light in its own space.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PATH_TRACER_AREA_RECTANGLE,
	LRG_PATH_TRACER_AREA_DISK,
	LRG_PATH_TRACER_AREA_SPHERE
} LrgPathTracerAreaShape;

LRG_AVAILABLE_IN_ALL
GType lrg_path_tracer_area_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PATH_TRACER_AREA_SHAPE (lrg_path_tracer_area_shape_get_type ())

/* ==========================================================================
 * LrgPathTracerSettings
 * ========================================================================== */

#define LRG_TYPE_PATH_TRACER_SETTINGS (lrg_path_tracer_settings_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPathTracerSettings, lrg_path_tracer_settings, LRG, PATH_TRACER_SETTINGS, GObject)

/**
 * lrg_path_tracer_settings_new:
 *
 * Creates settings with the defaults (640 x 360, 64 samples, 8 bounces,
 * denoised).  All values are properties.
 *
 * Returns: (transfer full): a new #LrgPathTracerSettings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerSettings * lrg_path_tracer_settings_new (void);

/**
 * lrg_path_tracer_settings_copy:
 * @self: an #LrgPathTracerSettings
 *
 * Returns: (transfer full): new settings with the same values
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerSettings * lrg_path_tracer_settings_copy (LrgPathTracerSettings *self);

/**
 * lrg_path_tracer_settings_set_size:
 * @self: an #LrgPathTracerSettings
 * @width: picture width in pixels
 * @height: picture height in pixels
 *
 * Sets #LrgPathTracerSettings:width and #LrgPathTracerSettings:height.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_settings_set_size (LrgPathTracerSettings *self,
                                        guint                  width,
                                        guint                  height);

/* ==========================================================================
 * LrgPathTracer
 * ========================================================================== */

#define LRG_TYPE_PATH_TRACER (lrg_path_tracer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPathTracer, lrg_path_tracer, LRG, PATH_TRACER, GObject)

/**
 * lrg_path_tracer_new:
 *
 * Creates a path tracer with default settings, an empty scene and a black
 * sky.
 *
 * Returns: (transfer full): a new #LrgPathTracer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracer * lrg_path_tracer_new (void);

/**
 * lrg_path_tracer_get_settings:
 * @self: an #LrgPathTracer
 *
 * Returns: (transfer none): the settings the next render uses
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPathTracerSettings * lrg_path_tracer_get_settings (LrgPathTracer *self);

/**
 * lrg_path_tracer_set_settings:
 * @self: an #LrgPathTracer
 * @settings: (nullable): the settings, %NULL for the defaults
 *
 * Replaces the settings object.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_settings (LrgPathTracer         *self,
                                   LrgPathTracerSettings *settings);

/**
 * lrg_path_tracer_clear:
 * @self: an #LrgPathTracer
 *
 * Removes meshes, instances, lights, environment, water and smoke.  The
 * camera, the lens, the settings and the last picture stay.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_clear (LrgPathTracer *self);

/* --- camera --------------------------------------------------------------- */

/**
 * lrg_path_tracer_set_camera:
 * @self: an #LrgPathTracer
 * @camera: the camera (position, target, up, vertical field of view or
 *   orthographic height)
 * @end: (nullable): the camera at the end of the frame, for motion blur
 *
 * Takes over the current pose of @camera.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_camera (LrgPathTracer *self,
                                 LrgCamera3D   *camera,
                                 LrgCamera3D   *end);

/**
 * lrg_path_tracer_set_view:
 * @self: an #LrgPathTracer
 * @view: the view; its width and height are ignored
 * @end: (nullable): the view at the end of the frame
 *
 * lrg_path_tracer_set_camera() from an #LrgWorld3DView.  The cull mask
 * selects the render layers that are drawn.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_view (LrgPathTracer        *self,
                               const LrgWorld3DView *view,
                               const LrgWorld3DView *end);

/**
 * lrg_path_tracer_set_lens:
 * @self: an #LrgPathTracer
 * @sensor_height: the height of the film or sensor in world units (0.024
 *   for a full-frame camera when a unit is a metre; larger for a scene of
 *   larger units)
 * @f_number: the f-number (1.4 blurs much, 16 little); 0 = a pinhole:
 *   everything is sharp
 * @focus_distance: the distance along the view axis that is sharp; may be
 *   infinite
 * @blades: aperture blades (3 or more give polygonal highlights); 0 =
 *   round
 * @blade_rotation: rotation of the aperture in degrees
 *
 * Sets the lens.  The focal length follows from the field of view and the
 * sensor; the aperture is the focal length divided by @f_number.  An
 * orthographic camera has no lens blur.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_lens (LrgPathTracer *self,
                               gfloat         sensor_height,
                               gfloat         f_number,
                               gfloat         focus_distance,
                               guint          blades,
                               gfloat         blade_rotation);

/**
 * lrg_path_tracer_get_lens_radius:
 * @self: an #LrgPathTracer
 *
 * Returns: the aperture radius in world units with the current camera; 0
 *   for a pinhole
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_path_tracer_get_lens_radius (LrgPathTracer *self);

/**
 * lrg_path_tracer_set_shutter:
 * @self: an #LrgPathTracer
 * @open: when the shutter opens, 0 .. 1 of the frame
 * @close: when it closes
 *
 * Start and end transforms are the moments 0 and 1.  The default 0 .. 0.5
 * is the classic 180 degree shutter; equal values freeze the motion.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_shutter (LrgPathTracer *self,
                                  gfloat         open,
                                  gfloat         close);

/**
 * lrg_path_tracer_set_shot:
 * @self: an #LrgPathTracer
 * @shot: a camera at one moment, as an #LrgPhysicalCamera gives it
 * @end: (nullable): the shot at the end of the frame, for motion blur
 *
 * Sets view, lens and shutter in one go: lrg_path_tracer_set_view(),
 * lrg_path_tracer_set_lens() with a round aperture (oval for an
 * anamorphic lens) and lrg_path_tracer_set_shutter().  A pinhole is sharp
 * and a closed shutter freezes motion.  The exposure is not the tracer's:
 * give #LrgCameraShot.exposure to lrg_path_tracer_to_image().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_shot (LrgPathTracer       *self,
                               const LrgCameraShot *shot,
                               const LrgCameraShot *end);

/* --- geometry --------------------------------------------------------------- */

/**
 * lrg_path_tracer_add_mesh:
 * @self: an #LrgPathTracer
 * @mesh: the geometry (copied)
 *
 * Stores a mesh.  It is not visible until an instance places it.  Normals
 * are the mesh's own, else smooth or flat as its smooth flag says.
 *
 * Returns: the mesh number, or %LRG_PATH_TRACER_INVALID_ID for an empty or
 *   broken mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_mesh (LrgPathTracer     *self,
                                const LrgMeshData *mesh);

/**
 * lrg_path_tracer_set_mesh_material:
 * @self: an #LrgPathTracer
 * @mesh: a mesh number
 * @slot: a material slot of the mesh
 * @material: (nullable): an #LrgMaterial or #LrgMaterial3D
 *
 * Sets the material of one slot for every instance of the mesh that has no
 * material of its own.  A slot without one uses slot 0's.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_mesh_material (LrgPathTracer *self,
                                        guint          mesh,
                                        guint          slot,
                                        GObject       *material);

/**
 * lrg_path_tracer_add_instance:
 * @self: an #LrgPathTracer
 * @mesh: a mesh number
 * @material: (nullable): an #LrgMaterial or #LrgMaterial3D for all of it;
 *   %NULL uses the mesh's materials
 * @matrix: (array fixed-size=16) (nullable): column-major object to world
 *   transform, %NULL = identity
 * @end_matrix: (array fixed-size=16) (nullable): the transform at the end
 *   of the frame, for motion blur
 *
 * Places a mesh in the scene.  Materials are read when a render starts.
 *
 * Returns: the instance number, or %LRG_PATH_TRACER_INVALID_ID for an
 *   unknown mesh or a transform that cannot be inverted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_instance (LrgPathTracer *self,
                                    guint          mesh,
                                    GObject       *material,
                                    const gfloat  *matrix,
                                    const gfloat  *end_matrix);

/**
 * lrg_path_tracer_add_instances:
 * @self: an #LrgPathTracer
 * @mesh: a mesh number
 * @material: (nullable): as for lrg_path_tracer_add_instance()
 * @matrices: (array length=n_floats): 16 column-major floats per instance
 * @n_floats: length of @matrices
 * @colors: (array length=n_colors) (nullable): 3 linear floats per
 *   instance that multiply its base colour, or %NULL
 * @n_colors: length of @colors
 *
 * Places a mesh many times (feathers, leaves, stones).  Transforms that
 * cannot be inverted are skipped.
 *
 * Returns: the number of instances added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_instances (LrgPathTracer *self,
                                     guint          mesh,
                                     GObject       *material,
                                     const gfloat  *matrices,
                                     gsize          n_floats,
                                     const gfloat  *colors,
                                     gsize          n_colors);

/**
 * lrg_path_tracer_add_instance_set:
 * @self: an #LrgPathTracer
 * @set: placed copies of a few meshes, from an #LrgScatter or
 *   lrg_groom_coat_layer_to_instances()
 * @material: (nullable): as for lrg_path_tracer_add_instance()
 * @matrix: (array fixed-size=16) (nullable): moves the whole set, %NULL =
 *   identity
 *
 * Adds the set's prototypes as meshes, in their order, and places its
 * instances with their colours (alpha is not used).  With a %NULL
 * @material, lrg_path_tracer_set_mesh_material() can give the prototypes
 * theirs; the first one's number is what lrg_path_tracer_get_n_meshes()
 * returned before the call.  An empty prototype gets no number.
 *
 * Returns: the number of instances added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_instance_set (LrgPathTracer  *self,
                                        LrgInstanceSet *set,
                                        GObject        *material,
                                        const gfloat   *matrix);

/**
 * lrg_path_tracer_set_instance_matrix:
 * @self: an #LrgPathTracer
 * @instance: an instance number
 * @matrix: (array fixed-size=16): the transform
 * @end_matrix: (array fixed-size=16) (nullable): the one at the end of the
 *   frame
 *
 * Moves an instance.  The mesh is not processed again, so animating
 * instances between renders is cheap.
 *
 * Returns: %FALSE for an unknown instance or a transform that cannot be
 *   inverted (nothing changes)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_set_instance_matrix (LrgPathTracer *self,
                                              guint          instance,
                                              const gfloat  *matrix,
                                              const gfloat  *end_matrix);

/**
 * lrg_path_tracer_set_instance_color:
 * @self: an #LrgPathTracer
 * @instance: an instance number
 * @r: linear red that multiplies the base colour
 * @g: linear green
 * @b: linear blue
 *
 * Varies one instance without another material.  What the product has
 * above 1 is cut: a surface reflects no more light than it gets.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_instance_color (LrgPathTracer *self,
                                         guint          instance,
                                         gfloat         r,
                                         gfloat         g,
                                         gfloat         b);

/**
 * lrg_path_tracer_set_instance_visibility:
 * @self: an #LrgPathTracer
 * @instance: an instance number
 * @visibility: which rays meet it
 *
 * Hides an object from the camera, from shadows or from reflections.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_instance_visibility (LrgPathTracer           *self,
                                              guint                    instance,
                                              LrgPathTracerVisibility  visibility);

/**
 * lrg_path_tracer_set_material_image:
 * @self: an #LrgPathTracer
 * @material: the material
 * @slot: the texture slot
 * @image: (nullable): the image for it, or %NULL to forget it
 *
 * Gives a texture slot an image in memory.  Texture references of
 * materials load by themselves without a window; this is for images made
 * in code.  A texture that lives only on the GPU is read back, which needs
 * the window that owns it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_material_image (LrgPathTracer   *self,
                                         LrgMaterial     *material,
                                         LrgMaterialSlot  slot,
                                         GrlImage        *image);

/* --- light -------------------------------------------------------------------- */

/**
 * lrg_path_tracer_add_light:
 * @self: an #LrgPathTracer
 * @desc: the light
 * @radius: its size, which softens shadows: the radius in world units of a
 *   point or spot light, the angular radius in degrees of a directional
 *   one; negative = #LrgPathTracerSettings:light-radius or
 *   #LrgPathTracerSettings:sun-angle
 *
 * Adds a directional, point or spot light.  Its strength is that of
 * real-time drawing: colour x intensity in display space, with the
 * engine's falloff to the light's range, unless
 * #LrgPathTracerSettings:inverse-square is set.  It always casts shadows.
 *
 * Returns: %FALSE for a light that is disabled or black or has a number
 *   that is not finite
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_add_light (LrgPathTracer        *self,
                                    const LrgLight3DDesc *desc,
                                    gfloat                radius);

/**
 * lrg_path_tracer_add_area_light:
 * @self: an #LrgPathTracer
 * @shape: the shape
 * @matrix: (array fixed-size=16) (nullable): its transform
 * @width: size along X (the diameter of a disk or sphere)
 * @depth: size along Z
 * @radiance: (array fixed-size=3): linear RGB radiance
 *
 * Adds a glowing surface with physical falloff.  It is an instance: it can
 * be moved and hidden from the camera
 * (lrg_path_tracer_set_instance_visibility()).
 *
 * Returns: the instance number, or %LRG_PATH_TRACER_INVALID_ID
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_area_light (LrgPathTracer          *self,
                                      LrgPathTracerAreaShape  shape,
                                      const gfloat           *matrix,
                                      gfloat                  width,
                                      gfloat                  depth,
                                      const gfloat           *radiance);

/**
 * lrg_path_tracer_set_environment:
 * @self: an #LrgPathTracer
 * @environment: (nullable): the sky, %NULL for the flat sky colour
 *
 * Lights the scene with an environment and shows it behind.  It is sampled
 * when a render starts.  Its fog takes lrg_path_tracer_set_atmosphere().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_environment (LrgPathTracer  *self,
                                      LrgEnvironment *environment);

/**
 * lrg_path_tracer_set_atmosphere:
 * @self: an #LrgPathTracer
 * @environment: (nullable): where the settings come from, %NULL for clear
 *   air
 *
 * Takes over the fog of @environment (lrg_environment_set_fog(),
 * lrg_environment_set_fog_height()) and its light shafts
 * (lrg_environment_set_volumetric()) as they are now, each when it is on.
 * Both look as in real time: the fog covers surfaces and leaves the sky
 * alone, the scattered light of the directional lights lies over
 * everything and is cut by shadows.  They are seen by the camera, in
 * mirrors and through glass; light bouncing between surfaces does not
 * meet them.  lrg_path_tracer_add_world() calls this,
 * lrg_path_tracer_set_environment() does not.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_atmosphere (LrgPathTracer  *self,
                                     LrgEnvironment *environment);

/**
 * lrg_path_tracer_set_smoke:
 * @self: an #LrgPathTracer
 * @smoke: (nullable): smoke, or %NULL for none in the air
 *
 * Takes a copy of @smoke as it is now, instead of the last one.  Light is scattered in it as often as
 * it takes, dimmed by it on every way, also that to a lamp, so smoke throws
 * shadows and is seen in mirrors and through glass.
 * lrg_path_tracer_add_world() takes over the smoke of the world's
 * #LrgAirFlowComponent.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_smoke (LrgPathTracer *self,
                                LrgAirSmoke   *smoke);

/**
 * lrg_path_tracer_add_flame:
 * @self: an #LrgPathTracer
 * @flame: burning gas
 *
 * Takes a copy of @flame as it is now, besides what smoke and flames there are.  Its soot shines by
 * its heat and dims what is behind it.  What burns without soot, a blue flame, is not seen.  For
 * the light on other things there has to be a lamp; the one of a `flame3d` is there.
 * lrg_path_tracer_add_world() takes over all flames of a world; lrg_path_tracer_clear() drops
 * them.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_add_flame (LrgPathTracer *self,
                                LrgFlame      *flame);

/**
 * lrg_path_tracer_set_sky_color:
 * @self: an #LrgPathTracer
 * @r: linear red
 * @g: linear green
 * @b: linear blue
 *
 * The even sky used without an environment (default black).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_sky_color (LrgPathTracer *self,
                                    gfloat         r,
                                    gfloat         g,
                                    gfloat         b);

/**
 * lrg_path_tracer_set_water:
 * @self: an #LrgPathTracer
 * @water: (nullable): the water, %NULL for none
 *
 * Replaces every body of water by this one.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_water (LrgPathTracer      *self,
                                LrgPathTracerWater *water);

/**
 * lrg_path_tracer_add_water:
 * @self: an #LrgPathTracer
 * @water: another body of water
 *
 * Adds a body of water to those there are: a pool beside a lake, basins at
 * several heights.  They should not overlap.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_add_water (LrgPathTracer      *self,
                                LrgPathTracerWater *water);

/* --- worlds ------------------------------------------------------------------- */

/**
 * lrg_path_tracer_set_base_dir:
 * @self: an #LrgPathTracer
 * @dir: (nullable) (type filename): the directory relative asset paths
 *   resolve against, or %NULL for the working directory
 *
 * What lrg_world3d_renderer_set_base_dir() is to real-time drawing: where
 * the model files of a level lie.  Components with an asset manager ask it
 * first.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_base_dir (LrgPathTracer *self,
                                   const gchar   *dir);

/**
 * lrg_path_tracer_get_base_dir:
 * @self: an #LrgPathTracer
 *
 * Returns: (transfer none) (nullable) (type filename): the directory
 *   relative asset paths resolve against
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_path_tracer_get_base_dir (LrgPathTracer *self);

/**
 * lrg_path_tracer_add_world:
 * @self: an #LrgPathTracer
 * @world: the world
 *
 * Adds what @world shows at this moment: meshes, models, coats, terrain
 * with its painted layers and holes, foliage, posed characters, the finest
 * level of LOD objects, billboards and particles (turned to the camera),
 * tile maps, cloth, bent and broken things, voxel worlds, decals, every
 * body of water with the waves of its real-time surface, lights,
 * environment and fog, and the active camera when no camera was set, with
 * the lens and shutter of an #LrgPhysicalCamera beside it.  Components of
 * the game's own are asked for their render items.
 *
 * Sprites are turned to the camera as it is now, so set another camera
 * before.  What cannot be shown is listed by
 * lrg_path_tracer_get_left_out().
 *
 * Returns: the number of instances added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_add_world (LrgPathTracer *self,
                                 LrgWorld3D    *world);

/**
 * lrg_path_tracer_get_left_out:
 * @self: an #LrgPathTracer
 *
 * What the worlds of this scene contain and the picture will not show, one
 * line each: the kind of component and why.  Empty when nothing is
 * missing.
 *
 * Returns: (transfer full) (array zero-terminated=1): the lines, sorted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_path_tracer_get_left_out (LrgPathTracer *self);

/**
 * lrg_path_tracer_set_keep_assets:
 * @self: an #LrgPathTracer
 * @keep: whether to keep them
 *
 * Keeps model files, terrain chunks, texture files and meshes made in code
 * in memory after lrg_path_tracer_clear(), with their search trees, so that
 * the next lrg_path_tracer_add_world() only copies what moves or changes.
 * For a game that takes pictures while it runs: read the world once behind
 * a loading screen and every later picture starts quickly.  Files, meshes
 * and terrain chunks that change are read again and replace the old ones;
 * what no scene has shown for 16 scenes is freed, and the ground and grass
 * of a landscape around the camera (over 100 MB) one scene after the camera
 * went elsewhere.  Off by default; turning it off frees all of it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_set_keep_assets (LrgPathTracer *self,
                                      gboolean       keep);

/**
 * lrg_path_tracer_get_keep_assets:
 * @self: an #LrgPathTracer
 *
 * Returns: whether assets stay in memory between scenes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_get_keep_assets (LrgPathTracer *self);

/**
 * lrg_path_tracer_set_world_end:
 * @self: an #LrgPathTracer
 * @world: a world given to lrg_path_tracer_add_world(), one frame later
 *
 * Takes the present transforms of its entities as the end of their motion,
 * and the present shapes of characters, cloth and bent things as the end
 * of their movement: add the world, step it, call this, render.  Particles
 * and water stand still.
 *
 * Returns: the number of instances that moved
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_set_world_end (LrgPathTracer *self,
                                     LrgWorld3D    *world);

/* --- counts --------------------------------------------------------------------- */

/**
 * lrg_path_tracer_get_n_meshes:
 * @self: an #LrgPathTracer
 *
 * Returns: the number of meshes, area lights included
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_n_meshes (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_n_instances:
 * @self: an #LrgPathTracer
 *
 * Returns: the number of instances, area lights included
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_n_instances (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_n_triangles:
 * @self: an #LrgPathTracer
 *
 * Returns: the triangles of all instances (what the scene would hold
 *   without instancing)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_path_tracer_get_n_triangles (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_n_lights:
 * @self: an #LrgPathTracer
 *
 * Returns: the number of directional, point and spot lights
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_n_lights (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_n_waters:
 * @self: an #LrgPathTracer
 *
 * Returns: the number of flat bodies of water; rivers and lakes with an
 *   outline are instances
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_n_waters (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_n_decals:
 * @self: an #LrgPathTracer
 *
 * Returns: the number of decals
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_n_decals (LrgPathTracer *self);

/* --- rendering -------------------------------------------------------------------- */

/**
 * lrg_path_tracer_render:
 * @self: an #LrgPathTracer
 * @cancellable: (nullable): stops the render
 * @error: (nullable): return location for error
 *
 * Renders the picture and returns when it is done.  Emits
 * #LrgPathTracer::progress from this thread.  After cancellation the part
 * that was rendered is kept as the result, or the picture before when not
 * every pixel had a sample yet.
 *
 * Returns: %TRUE on success; %FALSE with #G_IO_ERROR_CANCELLED,
 *   #G_IO_ERROR_PENDING (already running), #G_IO_ERROR_INVALID_ARGUMENT
 *   (no camera) or #G_IO_ERROR_FAILED (no memory for a picture this large,
 *   or no threads)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_render (LrgPathTracer  *self,
                                 GCancellable   *cancellable,
                                 GError        **error);

/**
 * lrg_path_tracer_render_async:
 * @self: an #LrgPathTracer
 * @cancellable: (nullable): stops the render
 * @callback: (scope async): called when it is done
 * @user_data: data for @callback
 *
 * Renders on worker threads.  The scene is copied first, so it may be
 * changed meanwhile for the next render.  Copying reads textures, samples
 * the sky and prepares the water on the calling thread.  Progress and the
 * callback come in the caller's main context; lrg_path_tracer_get_canvas()
 * shows the picture so far during #LrgPathTracer::progress.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_render_async (LrgPathTracer       *self,
                                   GCancellable        *cancellable,
                                   GAsyncReadyCallback  callback,
                                   gpointer             user_data);

/**
 * lrg_path_tracer_render_finish:
 * @self: an #LrgPathTracer
 * @result: the result given to the callback
 * @error: (nullable): return location for error
 *
 * Returns: %TRUE on success, see lrg_path_tracer_render()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_render_finish (LrgPathTracer  *self,
                                        GAsyncResult   *result,
                                        GError        **error);

/**
 * lrg_path_tracer_prepare_world:
 * @self: an #LrgPathTracer
 * @world: the world pictures will be taken of
 *
 * Reads the models, terrain and textures of @world and builds their search
 * trees, and keeps them (lrg_path_tracer_set_keep_assets()), so that
 * lrg_path_tracer_capture_async() finds them ready.  For a loading screen:
 * it takes as long as reading does, the search trees are built by other threads
 * after that.  Clears the scene.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_prepare_world (LrgPathTracer *self,
                                    LrgWorld3D    *world);

/**
 * lrg_path_tracer_capture_async:
 * @self: an #LrgPathTracer
 * @world: the world of a running game
 * @camera: (nullable): the camera, %NULL for the world's active one with
 *   its lens and shutter; with another camera the lens is the one of
 *   lrg_path_tracer_set_lens()
 * @cancellable: (nullable): stops the render
 * @callback: (scope async): called when the picture is done
 * @user_data: data for @callback
 *
 * Takes a picture of a game that goes on.  This call copies what the
 * picture needs, on the thread of the game: afterwards the world may move,
 * change or be freed.  The picture is made by half of the processor's
 * cores (#LrgPathTracerSettings:threads chooses another number), behind
 * the game's own threads.
 * #LrgPathTracer::progress reports, and lrg_path_tracer_get_canvas() has
 * the picture so far.  Call lrg_path_tracer_capture_finish() in @callback;
 * while a picture is made another one fails with #G_IO_ERROR_PENDING.
 *
 * The callback and the progress need the main context of this thread to
 * run, as a game's loop does or g_main_context_iteration() between frames.
 *
 * The first picture of a world reads its files and builds its terrain,
 * which can take longer than a frame:
 * lrg_path_tracer_prepare_world() does that ahead.
 * lrg_path_tracer_get_snapshot_time() tells how long the copy took.
 *
 * Replaces the scene of @self and turns #LrgPathTracer:keep-assets on.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_capture_async (LrgPathTracer       *self,
                                    LrgWorld3D          *world,
                                    LrgCamera3D         *camera,
                                    GCancellable        *cancellable,
                                    GAsyncReadyCallback  callback,
                                    gpointer             user_data);

/**
 * lrg_path_tracer_capture_finish:
 * @self: an #LrgPathTracer
 * @result: the result given to the callback
 * @error: (nullable): return location for error
 *
 * Returns: %TRUE when the picture is done, see lrg_path_tracer_render()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_capture_finish (LrgPathTracer  *self,
                                         GAsyncResult   *result,
                                         GError        **error);

/**
 * lrg_path_tracer_get_snapshot_time:
 * @self: an #LrgPathTracer
 *
 * Returns: the seconds the last lrg_path_tracer_capture_async() kept its
 *   caller
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_path_tracer_get_snapshot_time (LrgPathTracer *self);

/**
 * lrg_path_tracer_is_running:
 * @self: an #LrgPathTracer
 *
 * Returns: whether a render is under way
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_path_tracer_is_running (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_canvas:
 * @self: an #LrgPathTracer
 * @output: which picture
 *
 * The result of the last render.  While one runs, only
 * %LRG_PATH_TRACER_OUTPUT_COLOR (the passes so far, not denoised) is new.
 *
 * Returns: (transfer none) (nullable): the canvas, or %NULL before a render
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgHdrCanvas * lrg_path_tracer_get_canvas (LrgPathTracer       *self,
                                           LrgPathTracerOutput  output);

/**
 * lrg_path_tracer_to_image:
 * @self: an #LrgPathTracer
 * @op: the tone map
 * @exposure: exposure in stops
 *
 * lrg_hdr_canvas_to_image() of the colour output, dithered.
 *
 * Returns: (transfer full) (nullable): an RGBA image, or %NULL before a
 *   render
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_path_tracer_to_image (LrgPathTracer      *self,
                                     LrgTonemapOperator  op,
                                     gfloat              exposure);

/**
 * lrg_path_tracer_follow_renderer:
 * @self: an #LrgPathTracer
 * @renderer: (nullable) (transfer none): what the game draws with, or %NULL
 *
 * Makes the pictures of lrg_path_tracer_capture_async() belong to the ones
 * on the screen.  Every capture takes over, from the quality the last frame
 * of @renderer had, #LrgPathTracerSettings:hdr-lighting and (from the
 * apparent size of the sun) #LrgPathTracerSettings:sun-angle, notes tone map
 * and exposure, automatic part included, for lrg_path_tracer_develop(), and
 * looks through the shot of lrg_world3d_renderer_set_camera_shot() when it
 * is given no camera.  A renderer without a quality has no tone map and cuts
 * suns off at white.  The renderer's own post chain, glow and sharpening are
 * not taken over.  @renderer is not kept alive.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_path_tracer_follow_renderer (LrgPathTracer      *self,
                                      LrgWorld3DRenderer *renderer);

/**
 * lrg_path_tracer_get_followed_renderer:
 * @self: an #LrgPathTracer
 *
 * Returns: (transfer none) (nullable): the renderer of
 *   lrg_path_tracer_follow_renderer(), while it exists
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderer * lrg_path_tracer_get_followed_renderer (LrgPathTracer *self);

/**
 * lrg_path_tracer_develop:
 * @self: an #LrgPathTracer
 *
 * lrg_path_tracer_to_image() with the tone map and the exposure the
 * followed renderer had at the capture; without one with neither.
 *
 * Returns: (transfer full) (nullable): an RGBA image, or %NULL before a
 *   render
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_path_tracer_develop (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_samples:
 * @self: an #LrgPathTracer
 *
 * Returns: the samples every pixel of the last picture has (fewer than
 *   asked for after a time limit or cancellation)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_path_tracer_get_samples (LrgPathTracer *self);

/**
 * lrg_path_tracer_get_render_time:
 * @self: an #LrgPathTracer
 *
 * Returns: the seconds the last render took
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_path_tracer_get_render_time (LrgPathTracer *self);

G_END_DECLS
