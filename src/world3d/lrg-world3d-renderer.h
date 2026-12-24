/* lrg-world3d-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorld3DRenderer: the shared 3D renderer.  It draws an #LrgWorld3D
 * (or any #LrgRenderList) through a camera: lights synced into an
 * #LrgLightSet, cascaded/cube shadow passes replaying the shadow-caster
 * list, the sky dome, the opaque, cutout and transparent passes, optional
 * static batching, debug draw and a preview post chain.  Games draw their
 * worlds with it and the editor viewport draws through it, so both look
 * the same.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-world3d.h"
#include "../graphics/lrg-light-set.h"
#include "../lighting/lrg-shadow-renderer.h"
#include "../graphics/lrg-sky-dome.h"
#include "../postprocess/lrg-post-processor.h"
#include "../postprocess/lrg-post-stack.h"
#include "../lighting/lrg-environment.h"
#include "../lighting/lrg-reflection-probe.h"
#include "../graphics/lrg-ssao.h"
#include "../graphics/lrg-decal.h"
#include "../graphics/lrg-material.h"
#include "../debug/lrg-debug-draw.h"
#include "../debug/lrg-frame-capture.h"
#include "lrg-render-quality.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Enumerations
 * ========================================================================== */

/**
 * LrgWorld3DRenderMode:
 * @LRG_WORLD3D_RENDER_MODE_LIT: textures and materials lit by the light
 *   set (sun, point lights, ambient, shadows)
 * @LRG_WORLD3D_RENDER_MODE_UNLIT: flat albedo (texture times colour)
 * @LRG_WORLD3D_RENDER_MODE_WIREFRAME: unlit triangles drawn as lines
 * @LRG_WORLD3D_RENDER_MODE_NORMALS: world-space normals as colours
 * @LRG_WORLD3D_RENDER_MODE_LIGHTING_ONLY: the lighting on a white surface
 * @LRG_WORLD3D_RENDER_MODE_OVERDRAW: every surface drawn additively in a
 *   constant dim colour without depth testing, so bright areas show where
 *   many layers cover the same pixel (a heat map of shading cost)
 * @LRG_WORLD3D_RENDER_MODE_UV: the texture coordinates as colours (U in
 *   red, V in green, wrapped to 0..1) over a checker that shows their
 *   density and seams
 * @LRG_WORLD3D_RENDER_MODE_LIGHT_COMPLEXITY: how many point and spot
 *   lights reach each pixel through the clustered grid (black: none,
 *   blue, green, yellow, red: 1, 2-3, 4-7, 8 or more)
 * @LRG_WORLD3D_RENDER_MODE_AO: the ambient occlusion alone on white: the
 *   material's occlusion times the SSAO term (this view runs the depth
 *   prepass and SSAO even while lrg_world3d_renderer_set_ssao_enabled()
 *   is off, with the parameters of lrg_world3d_renderer_get_ssao())
 * @LRG_WORLD3D_RENDER_MODE_REFLECTIONS: the indirect specular alone: the
 *   environment's prefiltered reflection (blended with the nearest
 *   reflection probes) at each surface's own roughness, without Fresnel;
 *   black without an environment
 * @LRG_WORLD3D_RENDER_MODE_RAYS: a lit frame, shown as where its
 *   reflections come from: a ray that hit something (red; yellow when its
 *   colour could be taken from the last picture), a ray that saw the sky
 *   (blue), the screen (green), the environment alone (grey); black
 *   without #LrgRenderQuality:ray-tracing (Since: 0.34)
 *
 * How the colour passes shade surfaces.  The values match
 * #LrgEditorRenderMode one to one, so the editor's viewport modes map
 * straight onto the runtime renderer.  OVERDRAW to REFLECTIONS are debug views:
 * they replace the colour passes' shading, clear to black and skip the
 * sky and the post chain, so their colours read as they are.
 */
typedef enum
{
	LRG_WORLD3D_RENDER_MODE_LIT,
	LRG_WORLD3D_RENDER_MODE_UNLIT,
	LRG_WORLD3D_RENDER_MODE_WIREFRAME,
	LRG_WORLD3D_RENDER_MODE_NORMALS,
	LRG_WORLD3D_RENDER_MODE_LIGHTING_ONLY,
	LRG_WORLD3D_RENDER_MODE_OVERDRAW,
	LRG_WORLD3D_RENDER_MODE_UV,
	LRG_WORLD3D_RENDER_MODE_LIGHT_COMPLEXITY,
	LRG_WORLD3D_RENDER_MODE_AO,
	LRG_WORLD3D_RENDER_MODE_REFLECTIONS,
	LRG_WORLD3D_RENDER_MODE_RAYS
} LrgWorld3DRenderMode;

LRG_AVAILABLE_IN_ALL
GType lrg_world3d_render_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WORLD3D_RENDER_MODE (lrg_world3d_render_mode_get_type ())

/**
 * LrgWorld3DRenderFlags:
 * @LRG_WORLD3D_RENDER_FLAG_NONE: none of the optional parts
 * @LRG_WORLD3D_RENDER_FLAG_SHADOWS: render the shadow passes of the
 *   light set's shadow renderer (lit modes, perspective views)
 * @LRG_WORLD3D_RENDER_FLAG_SKY: draw the sky dome behind the scene
 *   (perspective views)
 * @LRG_WORLD3D_RENDER_FLAG_POST: run the preview post chain of
 *   #LrgWorld3DRenderer:post-processor (needs a render texture target or
 *   the screen)
 * @LRG_WORLD3D_RENDER_FLAG_CLEAR: clear the target to
 *   #LrgWorld3DRenderer:background first
 * @LRG_WORLD3D_RENDER_FLAG_DEBUG_DRAW: draw #LrgWorld3DRenderer:debug-draw
 *   inside the 3D pass and its labels after it
 * @LRG_WORLD3D_RENDER_FLAG_BATCH_STATIC: merge the opaque meshes of static
 *   entities into an #LrgStaticBatch (lit mode only)
 *
 * The optional parts of a render.  See %LRG_WORLD3D_RENDER_FLAGS_DEFAULT.
 */
typedef enum /*< flags >*/
{
	LRG_WORLD3D_RENDER_FLAG_NONE         = 0,
	LRG_WORLD3D_RENDER_FLAG_SHADOWS      = 1 << 0,
	LRG_WORLD3D_RENDER_FLAG_SKY          = 1 << 1,
	LRG_WORLD3D_RENDER_FLAG_POST         = 1 << 2,
	LRG_WORLD3D_RENDER_FLAG_CLEAR        = 1 << 3,
	LRG_WORLD3D_RENDER_FLAG_DEBUG_DRAW   = 1 << 4,
	LRG_WORLD3D_RENDER_FLAG_BATCH_STATIC = 1 << 5
} LrgWorld3DRenderFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_world3d_render_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WORLD3D_RENDER_FLAGS (lrg_world3d_render_flags_get_type ())

/**
 * LRG_WORLD3D_RENDER_FLAGS_DEFAULT:
 *
 * The flags a new renderer starts with: shadows, sky, clear and debug
 * draw (post-processing and static batching off).
 */
#define LRG_WORLD3D_RENDER_FLAGS_DEFAULT \
	(LRG_WORLD3D_RENDER_FLAG_SHADOWS | LRG_WORLD3D_RENDER_FLAG_SKY | LRG_WORLD3D_RENDER_FLAG_CLEAR | \
	 LRG_WORLD3D_RENDER_FLAG_DEBUG_DRAW)

/**
 * LrgWorld3DRenderPass:
 * @LRG_WORLD3D_RENDER_PASS_SHADOW: shadow-caster draws (all shadow passes)
 * @LRG_WORLD3D_RENDER_PASS_SKY: the sky dome
 * @LRG_WORLD3D_RENDER_PASS_OPAQUE: opaque items (and static batch chunks)
 * @LRG_WORLD3D_RENDER_PASS_CUTOUT: alpha-tested items
 * @LRG_WORLD3D_RENDER_PASS_TRANSPARENT: blended items, back to front
 * @LRG_WORLD3D_RENDER_PASS_POST: the post chain
 * @LRG_WORLD3D_RENDER_PASS_PREPASS: opaque and cutout draws into the
 *   depth (and view-normal) prepass that SSAO and the volumetric fog read
 * @LRG_WORLD3D_RENDER_PASS_SSAO: the screen-space ambient occlusion pass
 *   (counts 1 when it ran)
 * @LRG_WORLD3D_RENDER_PASS_VOLUMETRIC: the volumetric fog march and
 *   composite (counts 1 when it ran)
 * @LRG_WORLD3D_RENDER_PASS_VELOCITY: where every pixel was a frame ago
 *   (Since: 0.34)
 * @LRG_WORLD3D_RENDER_PASS_SCREEN: occlusion, bounced light and contact
 *   shadows found on the screen (Since: 0.34)
 * @LRG_WORLD3D_RENDER_PASS_TEMPORAL: the average over the frames, upscaling
 *   and the measuring of the exposure (Since: 0.34)
 * @LRG_WORLD3D_RENDER_PASS_LENS: depth of field, motion blur, exposure,
 *   bloom and tone map of an #LrgRenderQuality or camera (Since: 0.34)
 * @LRG_WORLD3D_RENDER_PASS_RAYS: ray traced reflections, with the search
 *   trees they need (Since: 0.34)
 * @LRG_WORLD3D_RENDER_PASS_WEATHER: what stands under a roof, ripples, rain
 *   and splashes of an #LrgWetWeather (0.34)
 *
 * The passes a render can run.  A frame runs them in this order:
 * shadow, prepass, SSAO, sky, opaque, cutout, volumetric, transparent,
 * post (the values are in the order they were added, not frame order).  lrg_world3d_renderer_get_pass_count()
 * reports what each pass drew in the last render.
 */
typedef enum
{
	LRG_WORLD3D_RENDER_PASS_SHADOW,
	LRG_WORLD3D_RENDER_PASS_SKY,
	LRG_WORLD3D_RENDER_PASS_OPAQUE,
	LRG_WORLD3D_RENDER_PASS_CUTOUT,
	LRG_WORLD3D_RENDER_PASS_TRANSPARENT,
	LRG_WORLD3D_RENDER_PASS_POST,
	LRG_WORLD3D_RENDER_PASS_PREPASS,
	LRG_WORLD3D_RENDER_PASS_SSAO,
	LRG_WORLD3D_RENDER_PASS_VOLUMETRIC,
	LRG_WORLD3D_RENDER_PASS_VELOCITY,
	LRG_WORLD3D_RENDER_PASS_SCREEN,
	LRG_WORLD3D_RENDER_PASS_TEMPORAL,
	LRG_WORLD3D_RENDER_PASS_LENS,
	LRG_WORLD3D_RENDER_PASS_RAYS,
	LRG_WORLD3D_RENDER_PASS_WEATHER
} LrgWorld3DRenderPass;

LRG_AVAILABLE_IN_ALL
GType lrg_world3d_render_pass_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WORLD3D_RENDER_PASS (lrg_world3d_render_pass_get_type ())

/**
 * LRG_WORLD3D_RENDER_PASS_COUNT:
 *
 * The number of #LrgWorld3DRenderPass values.
 */
#define LRG_WORLD3D_RENDER_PASS_COUNT (15)

/* ==========================================================================
 * LrgWorld3DView
 * ========================================================================== */

typedef struct _LrgWorld3DView LrgWorld3DView;

/**
 * LrgWorld3DView:
 * @position: eye position in world space
 * @target: the point the eye looks at
 * @up: the up direction
 * @fovy: vertical field of view in degrees (perspective)
 * @ortho_height: visible height in world units (orthographic)
 * @orthographic: %TRUE for an orthographic projection
 * @near_plane: near clip distance (> 0)
 * @far_plane: far clip distance (> @near_plane)
 * @width: target width in pixels
 * @height: target height in pixels
 * @cull_mask: render layers the view sees (bit N = layer N)
 *
 * A camera as the renderer sees it: the same fields (and the same matrix
 * conventions, lrg_math3d_look_at() and lrg_math3d_perspective()) as the
 * editor's #LrgEditorView, plus a render-layer cull mask.  Fill one with
 * lrg_world3d_view_init() or lrg_world3d_view_init_from_camera().
 */
struct _LrgWorld3DView
{
	gfloat   position[3];
	gfloat   target[3];
	gfloat   up[3];
	gfloat   fovy;
	gfloat   ortho_height;
	gboolean orthographic;
	gfloat   near_plane;
	gfloat   far_plane;
	gfloat   width;
	gfloat   height;
	guint32  cull_mask;

	/*< private >*/
	gpointer _reserved[4];
};

LRG_AVAILABLE_IN_ALL
GType lrg_world3d_view_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WORLD3D_VIEW (lrg_world3d_view_get_type ())

/**
 * lrg_world3d_view_init:
 * @view: (out caller-allocates): the view to fill
 * @width: target width in pixels
 * @height: target height in pixels
 *
 * A perspective view at (8, 6, 8) looking at the origin with +Y up, a
 * 45 degree field of view, clip planes 0.05 and 2000, ortho height 10 and
 * every render layer (the editor's default camera).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_view_init (LrgWorld3DView *view,
                            gfloat          width,
                            gfloat          height);

/**
 * lrg_world3d_view_init_from_camera:
 * @view: (out caller-allocates): the view to fill
 * @camera: a 3D camera
 * @width: target width in pixels
 * @height: target height in pixels
 *
 * The view through @camera: its render pose (lrg_camera3d_get_render_pose(),
 * so fixed-step interpolation is honoured), up vector, field of view (the
 * ortho height for an orthographic camera, as raylib reads fovy), rlgl's
 * cull distances as clip planes and the camera's #LrgCamera:cull-mask.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_view_init_from_camera (LrgWorld3DView *view,
                                        LrgCamera3D    *camera,
                                        gfloat          width,
                                        gfloat          height);

/**
 * lrg_world3d_view_copy:
 * @view: a view
 *
 * Returns: (transfer full): a heap copy of @view
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DView * lrg_world3d_view_copy (const LrgWorld3DView *view);

/**
 * lrg_world3d_view_free:
 * @view: (nullable): a view from lrg_world3d_view_copy()
 *
 * Frees a heap view.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_view_free (LrgWorld3DView *view);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgWorld3DView, lrg_world3d_view_free)

/**
 * lrg_world3d_view_get_view_matrix:
 * @view: a view
 * @out: (out caller-allocates) (array fixed-size=16): the column-major
 *   view matrix
 *
 * The world-to-eye matrix (lrg_math3d_look_at()).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_view_get_view_matrix (const LrgWorld3DView *view,
                                       gfloat               *out);

/**
 * lrg_world3d_view_get_projection_matrix:
 * @view: a view
 * @out: (out caller-allocates) (array fixed-size=16): the column-major
 *   projection matrix
 *
 * The projection for the view's size: a perspective of @fovy degrees, or
 * an orthographic box @ortho_height high.  A non-positive near plane
 * becomes 0.05 and a far plane at or before it near + 1000, as in the
 * editor.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_view_get_projection_matrix (const LrgWorld3DView *view,
                                             gfloat               *out);

/* ==========================================================================
 * LrgWorld3DRenderer
 * ========================================================================== */

#define LRG_TYPE_WORLD3D_RENDERER (lrg_world3d_renderer_get_type ())

/**
 * LrgWorld3DRenderer:
 *
 * Draws render lists through a view.  It owns every GPU resource it
 * needs (primitive meshes, the render-mode shaders, model and texture
 * caches, post targets); they are created by the first GPU render and
 * freed by lrg_world3d_renderer_release().  The light set, shadow
 * renderer and sky dome live from construction on (their bookkeeping is
 * headless).  Without a window, or with #LrgWorld3DRenderer:headless
 * set, a render runs every pass without drawing and records what it
 * would draw (lrg_world3d_renderer_get_pass_count()).
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWorld3DRenderer, lrg_world3d_renderer, LRG, WORLD3D_RENDERER, GObject)

/**
 * LrgWorld3DAssetResolver:
 * @asset: an asset string as written in a component or level (a path
 *   relative to the base directory, an absolute path, or a GUID)
 * @user_data: the resolver's data
 *
 * Turns an asset string into an absolute file path, for example by
 * looking a GUID up in an asset database.  Returning %NULL falls back to
 * the default resolution (absolute paths unchanged, relative ones against
 * #LrgWorld3DRenderer:base-dir).
 *
 * Returns: (transfer full) (nullable) (type filename): the absolute path
 */
typedef gchar * (*LrgWorld3DAssetResolver) (const gchar *asset,
                                            gpointer     user_data);

/**
 * lrg_world3d_renderer_new:
 *
 * Creates a renderer with %LRG_WORLD3D_RENDER_FLAGS_DEFAULT, the lit mode,
 * a dark blue background and the fallback sun on.  No GPU resources are
 * allocated until the first render.
 *
 * Returns: (transfer full): a new #LrgWorld3DRenderer
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderer * lrg_world3d_renderer_new (void);

/* --- Rendering ----------------------------------------------------------- */

/**
 * lrg_world3d_renderer_render:
 * @self: an #LrgWorld3DRenderer
 * @world: the world to draw
 * @camera: (nullable): the camera, or %NULL for the world's active camera
 *   (lrg_world3d_get_active_camera(), which must be an #LrgCamera3D)
 * @target: (nullable): the render texture to draw into, or %NULL for the
 *   screen (then call it between BeginDrawing() and EndDrawing())
 * @width: target width in pixels, or 0 for the target's (or the
 *   screen's) width
 * @height: target height in pixels, or 0 for the target's (or the
 *   screen's) height
 *
 * The game entry point: collects @world's render list for @camera
 * (lrg_world3d_collect_render(): layer cull mask, frustum culling,
 * sorting, the registered lights), then draws it like
 * lrg_world3d_renderer_render_list() into @target or the screen.
 *
 * Returns: %TRUE when something was drawn on the GPU; %FALSE without a
 *   camera, or when the render only recorded (headless)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_render (LrgWorld3DRenderer *self,
                                      LrgWorld3D         *world,
                                      LrgCamera3D        *camera,
                                      GrlRenderTexture   *target,
                                      gint                width,
                                      gint                height);

/**
 * lrg_world3d_renderer_render_view:
 * @self: an #LrgWorld3DRenderer
 * @world: the world to draw
 * @view: the view (size and cull mask included)
 *
 * Collects every visible entity of @world (no frustum culling), keeps the
 * layers of @view's cull mask, sorts for @view's eye and draws into the
 * render target that is currently bound (a viewport's render texture, as
 * the editor's play view does).
 *
 * Returns: %TRUE when something was drawn on the GPU
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_render_view (LrgWorld3DRenderer   *self,
                                           LrgWorld3D           *world,
                                           const LrgWorld3DView *view);

/**
 * lrg_world3d_renderer_render_list:
 * @self: an #LrgWorld3DRenderer
 * @list: a render list (sorted: lrg_render_list_sort())
 * @view: the view (size and cull mask included)
 *
 * Draws @list into the render target that is currently bound:
 *
 * 1. syncs the list's lights into the light set
 *    (lrg_world3d_renderer_sync_lights());
 * 2. lit modes with %LRG_WORLD3D_RENDER_FLAG_SHADOWS in a perspective
 *    view: updates the shadow renderer around the view and replays the
 *    SHADOW_CASTER list once per pass (cascade or cube face) with the
 *    caster shader, keeping the items whose layer is in both the view's
 *    cull mask and the shadow renderer's caster mask;
 * 3. clears to #LrgWorld3DRenderer:background (%LRG_WORLD3D_RENDER_FLAG_CLEAR),
 *    into the post image when %LRG_WORLD3D_RENDER_FLAG_POST is on;
 * 4. loads the view's matrices, draws the sky (%LRG_WORLD3D_RENDER_FLAG_SKY,
 *    perspective only) and emits #LrgWorld3DRenderer::draw-background;
 * 5. the OPAQUE, CUTOUT (alpha cutoff 0.5) and TRANSPARENT (no depth
 *    writes) categories, each item with the render mode's shader;
 * 6. emits #LrgWorld3DRenderer::draw-overlay, draws the debug draw;
 * 7. ends the 3D mode, draws debug labels and runs the post chain.
 *
 * Items whose layer is not in the view's cull mask are skipped.  The
 * target is left bound with its 2D projection, ready for overlays.
 *
 * Returns: %TRUE when something was drawn on the GPU; %FALSE when the
 *   render only recorded (no window, or #LrgWorld3DRenderer:headless)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_render_list (LrgWorld3DRenderer   *self,
                                           LrgRenderList        *list,
                                           const LrgWorld3DView *view);

/**
 * lrg_world3d_renderer_get_render_list:
 * @self: an #LrgWorld3DRenderer
 *
 * The list lrg_world3d_renderer_render() and
 * lrg_world3d_renderer_render_view() collect into (reused every frame).
 *
 * Returns: (transfer none): the renderer's render list
 */
LRG_AVAILABLE_IN_ALL
LrgRenderList * lrg_world3d_renderer_get_render_list (LrgWorld3DRenderer *self);

/* --- Settings ------------------------------------------------------------ */

/**
 * lrg_world3d_renderer_set_render_mode:
 * @self: an #LrgWorld3DRenderer
 * @mode: the shading mode of the colour passes
 *
 * Sets #LrgWorld3DRenderer:render-mode.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_render_mode (LrgWorld3DRenderer   *self,
                                           LrgWorld3DRenderMode  mode);

/**
 * lrg_world3d_renderer_get_render_mode:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: the render mode
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderMode lrg_world3d_renderer_get_render_mode (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_flags:
 * @self: an #LrgWorld3DRenderer
 * @flags: the optional parts to run
 *
 * Sets #LrgWorld3DRenderer:flags.  The editor sets them before every
 * viewport render from the viewport's overlays.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_flags (LrgWorld3DRenderer    *self,
                                     LrgWorld3DRenderFlags  flags);

/**
 * lrg_world3d_renderer_get_flags:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: the render flags
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderFlags lrg_world3d_renderer_get_flags (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_background:
 * @self: an #LrgWorld3DRenderer
 * @color: the clear colour
 *
 * Sets the colour %LRG_WORLD3D_RENDER_FLAG_CLEAR clears to (the sky, when
 * drawn, covers it).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_background (LrgWorld3DRenderer *self,
                                          const GrlColor     *color);

/**
 * lrg_world3d_renderer_get_background:
 * @self: an #LrgWorld3DRenderer
 * @out: (out caller-allocates): the clear colour
 *
 * Gets the clear colour.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_get_background (LrgWorld3DRenderer *self,
                                          GrlColor           *out);

/**
 * lrg_world3d_renderer_set_ambient:
 * @self: an #LrgWorld3DRenderer
 * @color: the ambient light colour
 *
 * Sets the light set's ambient colour used from the next render on
 * (default 58, 62, 78).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_ambient (LrgWorld3DRenderer *self,
                                       const GrlColor     *color);

/**
 * lrg_world3d_renderer_set_fallback_sun:
 * @self: an #LrgWorld3DRenderer
 * @fallback_sun: whether a scene without a directional light gets the
 *   default sun
 *
 * Sets #LrgWorld3DRenderer:fallback-sun.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_fallback_sun (LrgWorld3DRenderer *self,
                                            gboolean            fallback_sun);

/**
 * lrg_world3d_renderer_get_fallback_sun:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether the default sun lights scenes without a directional
 *   light
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_fallback_sun (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_post_processor:
 * @self: an #LrgWorld3DRenderer
 * @processor: (nullable): the post chain to run with
 *   %LRG_WORLD3D_RENDER_FLAG_POST, or %NULL for none
 *
 * Sets #LrgWorld3DRenderer:post-processor.  With
 * %LRG_WORLD3D_RENDER_FLAG_POST the colour passes draw into a half-float
 * (RGBA16F, RGBA8 when the driver cannot) scene image of the view's size,
 * lrg_post_processor_process() runs every enabled effect of the processor
 * over it in priority order, and the result is copied into the target.
 * Any #LrgPostEffect works (bloom, tonemap, colour grade, vignette, FXAA,
 * custom effects).  A post stack in effect
 * (lrg_world3d_renderer_set_post_stack(), or the world's) replaces this
 * processor.  The scene image is kept per processor, so several
 * viewports can each use their own processor.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_post_processor (LrgWorld3DRenderer *self,
                                              LrgPostProcessor   *processor);

/**
 * lrg_world3d_renderer_get_post_processor:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the post processor
 */
LRG_AVAILABLE_IN_ALL
LrgPostProcessor * lrg_world3d_renderer_get_post_processor (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_new_preview_post_processor:
 *
 * A post processor with a subtle preview look, its effects in this order
 * (priorities 0, 10, 20, 30, 40): an #LrgBloom ("bloom", threshold 0.75,
 * intensity 0.6) on the HDR scene, an #LrgTonemap ("tonemap", filmic,
 * exposure +1 EV so display mid grey stays put, white point 4) that
 * rolls highlights above 1 off, an
 * #LrgVignette ("vignette", intensity 0.35, radius 0.55, smoothness
 * 0.45), an #LrgFxaa ("fxaa") and an #LrgColorGrade ("color-grade",
 * contrast 1.05, saturation 1.08).
 *
 * Returns: (transfer full): a new #LrgPostProcessor
 */
LRG_AVAILABLE_IN_ALL
LrgPostProcessor * lrg_world3d_renderer_new_preview_post_processor (void);

/**
 * lrg_world3d_renderer_set_debug_draw:
 * @self: an #LrgWorld3DRenderer
 * @debug_draw: (nullable): the debug draw to show, or %NULL for none
 *
 * Sets #LrgWorld3DRenderer:debug-draw.  With
 * %LRG_WORLD3D_RENDER_FLAG_DEBUG_DRAW each render calls
 * lrg_debug_draw_draw_3d() inside its 3D pass and
 * lrg_debug_draw_draw_labels() after it; it does not end the debug
 * frame, so one batch can be drawn into several views (call
 * lrg_debug_draw_end_frame() once per frame).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_debug_draw (LrgWorld3DRenderer *self,
                                          LrgDebugDraw       *debug_draw);

/**
 * lrg_world3d_renderer_get_debug_draw:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the debug draw
 */
LRG_AVAILABLE_IN_ALL
LrgDebugDraw * lrg_world3d_renderer_get_debug_draw (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_headless:
 * @self: an #LrgWorld3DRenderer
 * @headless: whether renders only record
 *
 * Sets #LrgWorld3DRenderer:headless.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_headless (LrgWorld3DRenderer *self,
                                        gboolean            headless);

/**
 * lrg_world3d_renderer_get_headless:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether renders only record
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_headless (LrgWorld3DRenderer *self);

/* --- Lighting ------------------------------------------------------------ */

/**
 * lrg_world3d_renderer_sync_lights:
 * @self: an #LrgWorld3DRenderer
 * @lights: (array length=n_lights) (nullable): the lights
 * @n_lights: the number of @lights
 *
 * Rebuilds the light set: the first enabled directional light becomes
 * the sun (its colour times its intensity; later directional lights are
 * ignored), every enabled point light a point light at its position with
 * its range as radius (10 when not positive), its intensity and its
 * colour.  The engine's 3D light set has no spot lights yet (0.9 M2 adds
 * them): spot lights are previewed as point lights.  Lights' layer masks
 * are not applied per surface.  Without a directional light the default
 * sun (direction 0.5, -0.75, -0.45, warm white) is used while
 * #LrgWorld3DRenderer:fallback-sun is on.  Every render does this from its
 * list's lights; it works without a window.
 *
 * Returns: the number of the given lights in the set
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_sync_lights (LrgWorld3DRenderer   *self,
                                        const LrgLight3DDesc *lights,
                                        guint                 n_lights);

/**
 * lrg_world3d_renderer_has_scene_sun:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: %TRUE when the last light sync took the sun from the lights,
 *   %FALSE when it used the default sun (or none)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_has_scene_sun (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_sun_direction:
 * @self: an #LrgWorld3DRenderer
 * @out: (out caller-allocates) (array fixed-size=3): the unit direction
 *   sunlight travels
 *
 * Gets the sun direction of the last light sync (the sky dome's sun sits
 * opposite it).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_get_sun_direction (LrgWorld3DRenderer *self,
                                             gfloat             *out);

/**
 * lrg_world3d_renderer_get_light_set:
 * @self: an #LrgWorld3DRenderer
 *
 * The light set the lit modes draw with.  lrg_world3d_renderer_release()
 * replaces it (its shader belongs to the old context), so do not keep
 * the pointer across a release.
 *
 * Returns: (transfer none): the light set
 */
LRG_AVAILABLE_IN_ALL
LrgLightSet * lrg_world3d_renderer_get_light_set (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_shadow_renderer:
 * @self: an #LrgWorld3DRenderer
 *
 * The shadow maps (3 cascades of 2048 pixels over 60 units, 3x3 PCF,
 * strength 0.85 by default; configure point-light shadows on it with
 * lrg_shadow_renderer_set_points()).  Its caster mask filters the
 * shadow-caster replay.
 *
 * Returns: (transfer none): the shadow renderer
 */
LRG_AVAILABLE_IN_ALL
LrgShadowRenderer * lrg_world3d_renderer_get_shadow_renderer (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_sky_dome:
 * @self: an #LrgWorld3DRenderer
 *
 * The sky drawn with %LRG_WORLD3D_RENDER_FLAG_SKY.  Every render points
 * its sun opposite the light set's sun and sizes it to half the far plane
 * (1 .. 500 units).
 *
 * Returns: (transfer none): the sky dome
 */
LRG_AVAILABLE_IN_ALL
LrgSkyDome * lrg_world3d_renderer_get_sky_dome (LrgWorld3DRenderer *self);

/* --- Assets -------------------------------------------------------------- */

/**
 * lrg_world3d_renderer_set_base_dir:
 * @self: an #LrgWorld3DRenderer
 * @dir: (nullable) (type filename): the directory relative asset paths
 *   resolve against, or %NULL for the working directory
 *
 * Sets #LrgWorld3DRenderer:base-dir.  Changing it forgets the per-string
 * lookups; assets already loaded by absolute path stay cached.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_base_dir (LrgWorld3DRenderer *self,
                                        const gchar        *dir);

/**
 * lrg_world3d_renderer_get_base_dir:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (nullable) (type filename): the asset base directory
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_world3d_renderer_get_base_dir (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_asset_resolver:
 * @self: an #LrgWorld3DRenderer
 * @resolver: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the resolver, or %NULL for the default resolution
 * @user_data: data for @resolver
 * @destroy: (nullable): frees @user_data
 *
 * Installs a resolver for asset strings (GUIDs, virtual paths).  It runs
 * once per distinct string; the result is cached until the base
 * directory or the resolver changes.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_asset_resolver (LrgWorld3DRenderer      *self,
                                              LrgWorld3DAssetResolver  resolver,
                                              gpointer                 user_data,
                                              GDestroyNotify           destroy);

/**
 * lrg_world3d_renderer_resolve_asset:
 * @self: an #LrgWorld3DRenderer
 * @asset: an asset string
 *
 * Resolves @asset as the caches do: the resolver first, then absolute
 * paths unchanged and relative ones against the base directory (or the
 * working directory).
 *
 * Returns: (transfer full) (type filename): the absolute path
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_world3d_renderer_resolve_asset (LrgWorld3DRenderer *self,
                                            const gchar        *asset);

/**
 * lrg_world3d_renderer_get_model:
 * @self: an #LrgWorld3DRenderer
 * @asset: a model asset string (path or GUID)
 *
 * The cached model for @asset, loaded on first use (needs a window).
 * Failures are cached too and logged once.  Put the result in an
 * #LrgRenderItem's model field.
 *
 * Returns: (transfer none) (nullable): the model, or %NULL when it cannot
 *   be loaded (or there is no window)
 */
LRG_AVAILABLE_IN_ALL
GrlModel * lrg_world3d_renderer_get_model (LrgWorld3DRenderer *self,
                                           const gchar        *asset);

/**
 * lrg_world3d_renderer_get_texture:
 * @self: an #LrgWorld3DRenderer
 * @asset: an image asset string (path or GUID; .pep is decoded by graylib)
 *
 * As lrg_world3d_renderer_get_model(), for textures.
 *
 * Returns: (transfer none) (nullable): the texture
 */
LRG_AVAILABLE_IN_ALL
GrlTexture * lrg_world3d_renderer_get_texture (LrgWorld3DRenderer *self,
                                               const gchar        *asset);

/**
 * lrg_world3d_renderer_get_material:
 * @self: an #LrgWorld3DRenderer
 * @asset: a `.rmat` material asset (resolved like a model)
 *
 * The material cache: loads @asset with lrg_material_new_from_file() on
 * first use (its references resolve next to the file; its textures load
 * on the first draw) and keeps it until lrg_world3d_renderer_forget_asset()
 * or lrg_world3d_renderer_reload_asset() on its path.  Failures are
 * cached and reported once.  Works without a window.  The editor
 * viewport draws `material:` references of nodes with it.
 *
 * Returns: (transfer none) (nullable): the material, %NULL when it could
 *   not be loaded
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial * lrg_world3d_renderer_get_material (LrgWorld3DRenderer *self,
                                                 const gchar        *asset);

/**
 * lrg_world3d_renderer_is_asset_missing:
 * @self: an #LrgWorld3DRenderer
 * @asset: an asset string
 *
 * Works without a window.
 *
 * Returns: %TRUE when @asset resolves to a file that does not exist, or
 *   whose load already failed
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_is_asset_missing (LrgWorld3DRenderer *self,
                                                const gchar        *asset);

/**
 * lrg_world3d_renderer_forget_asset:
 * @self: an #LrgWorld3DRenderer
 * @abs_path: (type filename): absolute path of an asset that changed
 *
 * Drops the cached copy so the next use loads it again (live reload).
 * Unknown paths are ignored.  Items of a list built before the call may
 * still point at the dropped model: rebuild the list.
 *
 * Returns: %TRUE when something was cached for @abs_path
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_forget_asset (LrgWorld3DRenderer *self,
                                            const gchar        *abs_path);

/**
 * lrg_world3d_renderer_reload_asset:
 * @self: an #LrgWorld3DRenderer
 * @abs_path: (type filename): absolute path of a model or image
 *
 * Forgets @abs_path and loads it again right away (a model when it was
 * cached as one or has a model extension, a texture otherwise).
 *
 * Returns: %TRUE when the new copy loaded (needs a window)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_reload_asset (LrgWorld3DRenderer *self,
                                            const gchar        *abs_path);

/**
 * lrg_world3d_renderer_get_generation:
 * @self: an #LrgWorld3DRenderer
 *
 * A counter bumped whenever cached assets or their resolution changed
 * (forget, reload, base directory, resolver), for views that render on
 * demand.
 *
 * Returns: the generation
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_get_generation (LrgWorld3DRenderer *self);

/* --- Statistics ---------------------------------------------------------- */

/**
 * lrg_world3d_renderer_get_drawn:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: the draws (items, model meshes, batch chunks, shadow casters)
 *   of the last render, recorded ones included
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_get_drawn (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_pass_count:
 * @self: an #LrgWorld3DRenderer
 * @pass: a pass
 *
 * What @pass drew in the last render (GPU or recorded): items for the
 * colour passes and the shadow pass (each caster once per shadow pass),
 * 1 for a sky or post pass that ran, 0 otherwise.
 *
 * Returns: the count
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_get_pass_count (LrgWorld3DRenderer   *self,
                                           LrgWorld3DRenderPass  pass);

/**
 * lrg_world3d_renderer_get_recorded_entity:
 * @self: an #LrgWorld3DRenderer
 * @pass: %LRG_WORLD3D_RENDER_PASS_SHADOW, _OPAQUE, _CUTOUT or _TRANSPARENT
 * @index: a draw index below lrg_world3d_renderer_get_pass_count()
 *
 * The entity of the @index-th draw of @pass in the last render, in draw
 * order (for tests and profilers).  Batched static items are not listed.
 *
 * Returns: (transfer none) (nullable): the entity, %NULL for an item
 *   without one or an index out of range
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_world3d_renderer_get_recorded_entity (LrgWorld3DRenderer   *self,
                                                        LrgWorld3DRenderPass  pass,
                                                        guint                 index);

/**
 * lrg_world3d_renderer_get_shadow_pass_count:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: the shadow passes (cascades and cube faces) the last render
 *   ran, recorded ones included
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_get_shadow_pass_count (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_batched_count:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: the static items the last render drew through the static
 *   batch instead of one by one
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_get_batched_count (LrgWorld3DRenderer *self);

/* --- Resources ----------------------------------------------------------- */

/**
 * lrg_world3d_renderer_get_shader_source:
 * @name: "scene.vs", "lit.fs", "unlit.fs" or "normals.fs"
 *
 * The built-in GLSL 330 of the render-mode shaders: the vertex shader of
 * every mode, the fallback lit shader (one two-sided directional light
 * plus ambient, used when the light set's shader is unavailable), the
 * unlit and normals modes.  (The post pass of 0.8 is gone: post effects
 * run through lrg_post_processor_process().)  The readable copies live in
 * data/editor/shaders/@name.glsl.
 *
 * Returns: (nullable): the source, or %NULL for an unknown name
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_world3d_renderer_get_shader_source (const gchar *name);


/* ==========================================================================
 * Environment, SSAO, decals, post stack (0.9.0)
 * ========================================================================== */

/**
 * lrg_world3d_renderer_set_environment:
 * @self: an #LrgWorld3DRenderer
 * @environment: (nullable): the environment to render with, or %NULL
 *
 * Sets the renderer's own environment (sky, image-based lighting,
 * reflection probes, fog, volumetric fog).  It overrides the rendered
 * world's (lrg_world3d_get_environment()) and the fallback
 * (lrg_world3d_renderer_set_fallback_look()); with none, the renderer
 * draws its sky dome and the flat #LrgWorld3DRenderer ambient as before
 * 0.9.0.  lrg_world3d_renderer_render_list() has no world, so only this
 * one applies there (the editor viewport sets the level's here).  The
 * renderer holds a reference; a dirty environment is baked lazily before
 * the next frame (see lrg_world3d_renderer_bake_environment()).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_environment (LrgWorld3DRenderer *self,
                                           LrgEnvironment     *environment);

/**
 * lrg_world3d_renderer_get_environment:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the renderer's own environment
 *   (not the world's)
 */
LRG_AVAILABLE_IN_ALL
LrgEnvironment * lrg_world3d_renderer_get_environment (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_active_environment:
 * @self: an #LrgWorld3DRenderer
 *
 * The environment the last render used: the renderer's own, else the
 * rendered world's, else the fallback, else %NULL.
 *
 * Returns: (transfer none) (nullable): that environment
 */
LRG_AVAILABLE_IN_ALL
LrgEnvironment * lrg_world3d_renderer_get_active_environment (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_post_stack:
 * @self: an #LrgWorld3DRenderer
 * @stack: (nullable): a post stack, or %NULL
 *
 * Sets the renderer's own post stack (a `.rpost` look).  It overrides the
 * rendered world's (lrg_world3d_get_post_stack()) and the fallback
 * (lrg_world3d_renderer_set_fallback_look()).  While a stack is in
 * effect and %LRG_WORLD3D_RENDER_FLAG_POST is set, the renderer builds
 * the stack into an internal #LrgPostProcessor (rebuilt whenever the
 * stack or its contents change) and runs that instead of
 * #LrgWorld3DRenderer:post-processor.  The renderer holds a reference.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_post_stack (LrgWorld3DRenderer *self,
                                          LrgPostStack       *stack);

/**
 * lrg_world3d_renderer_get_post_stack:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the renderer's own post stack
 *   (not the world's)
 */
LRG_AVAILABLE_IN_ALL
LrgPostStack * lrg_world3d_renderer_get_post_stack (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_fallback_look:
 * @self: an #LrgWorld3DRenderer
 * @environment: (nullable): the environment to use when neither the
 *   renderer nor the rendered world has one
 * @stack: (nullable): the post stack to use when neither the renderer
 *   nor the rendered world has one
 *
 * Sets the lowest layer of the look.  Precedence, highest first: the
 * renderer's own (lrg_world3d_renderer_set_environment(),
 * lrg_world3d_renderer_set_post_stack(): an override slot for callers,
 * such as a `.rpost` editor previewing a stack), then the rendered
 * world's (lrg_world3d_get_environment(), lrg_world3d_get_post_stack()),
 * then this fallback.  The editor viewport feeds the edited level's
 * `environment:` block and its `post_stack:` here every render, so the
 * level look shows while authoring without taking the override slot.
 * The renderer holds references; %NULL clears a layer.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_fallback_look (LrgWorld3DRenderer *self,
                                             LrgEnvironment     *environment,
                                             LrgPostStack       *stack);

/**
 * lrg_world3d_renderer_set_ssao_enabled:
 * @self: an #LrgWorld3DRenderer
 * @enabled: whether to run the depth prepass and SSAO
 *
 * Turns screen-space ambient occlusion on or off (default off).  When on,
 * lit perspective renders draw the opaque and cutout items into an
 * #LrgDepthPrepass, run lrg_ssao_render() on it and the lit shader
 * multiplies its indirect light by the result.  Tune it through
 * lrg_world3d_renderer_get_ssao().
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_ssao_enabled (LrgWorld3DRenderer *self,
                                            gboolean            enabled);

/**
 * lrg_world3d_renderer_get_ssao_enabled:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether SSAO runs
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_ssao_enabled (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_ssao:
 * @self: an #LrgWorld3DRenderer
 *
 * The SSAO pass the renderer runs (radius, bias, intensity, power,
 * kernel size, half resolution, blur).  Always exists, also while SSAO is
 * off.
 *
 * Returns: (transfer none): the SSAO object
 */
LRG_AVAILABLE_IN_ALL
LrgSsao * lrg_world3d_renderer_get_ssao (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_decal_set:
 * @self: an #LrgWorld3DRenderer
 *
 * The decals the lit shader projects.  Before each lit frame of
 * lrg_world3d_renderer_render() / lrg_world3d_renderer_render_view() the
 * set is refilled from the world's #LrgDecalComponent<!-- -->s; for
 * lrg_world3d_renderer_render_list() (no world) add decals to it
 * directly.  Empty sets cost nothing.
 *
 * Returns: (transfer none): the decal set
 */
LRG_AVAILABLE_IN_ALL
LrgDecalSet * lrg_world3d_renderer_get_decal_set (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_decals_enabled:
 * @self: an #LrgWorld3DRenderer
 * @enabled: whether the lit shader projects decals
 *
 * Turns decal projection on or off (default on).
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_decals_enabled (LrgWorld3DRenderer *self,
                                              gboolean            enabled);

/**
 * lrg_world3d_renderer_get_decals_enabled:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether decals are projected
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_decals_enabled (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_ibl_enabled:
 * @self: an #LrgWorld3DRenderer
 * @enabled: whether a baked environment lights the scene
 *
 * Image-based lighting on or off (default on).  With it on and an
 * environment in effect whose IBL is enabled, the indirect light is the
 * environment's irradiance and prefiltered reflection (blended with the
 * nearest two ready reflection probes); off, it is the flat ambient
 * colour.  The environment's sky is drawn either way.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_ibl_enabled (LrgWorld3DRenderer *self,
                                           gboolean            enabled);

/**
 * lrg_world3d_renderer_get_ibl_enabled:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether image-based lighting is used
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_ibl_enabled (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_volumetric_enabled:
 * @self: an #LrgWorld3DRenderer
 * @enabled: whether to march the environment's volumetric fog
 *
 * Volumetric fog on or off (default on).  It only runs when the
 * environment in effect enables it (a volumetric density above 0), in
 * lit perspective renders; it needs the depth prepass, which then runs
 * even with SSAO off.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_volumetric_enabled (LrgWorld3DRenderer *self,
                                                  gboolean            enabled);

/**
 * lrg_world3d_renderer_get_volumetric_enabled:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether volumetric fog may run
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_volumetric_enabled (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_bake_environment:
 * @self: an #LrgWorld3DRenderer
 * @error: return location for a #GError
 *
 * Bakes the renderer's own environment (else the one the last render
 * used) when lrg_environment_needs_bake() says so: radiance, irradiance,
 * prefiltered specular and BRDF maps.  Renders also bake lazily before
 * their first frame, so calling this is only needed to move the cost to
 * a loading screen.  Needs a window; call it outside BeginDrawing().
 * Without an environment or a window it does nothing.
 *
 * Returns: %TRUE when nothing needed baking or the bake succeeded, else
 *   %FALSE with an %LRG_ENVIRONMENT_ERROR
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_bake_environment (LrgWorld3DRenderer  *self,
                                                GError             **error);

/**
 * lrg_world3d_renderer_capture_probes:
 * @self: an #LrgWorld3DRenderer
 * @world: (nullable): the world to capture, or %NULL to capture the
 *   renderer's current render list (the last list rendered)
 *
 * Captures every reflection probe of the environment in effect (the
 * renderer's own, else @world's): for each probe the six faces are drawn
 * with this renderer's lit opaque and cutout passes (no shadows,
 * transparency, post or debug draw) around the probe's position, then
 * prefiltered.  Probes reflect the sky behind the scene.  Needs a
 * window; call it outside BeginDrawing().  #LrgReflectionProbeComponent
 * puts its probe on the world's environment, so after loading a level
 * one call captures all of them.
 *
 * Returns: the number of probes captured
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_renderer_capture_probes (LrgWorld3DRenderer *self,
                                           LrgWorld3D         *world);

/**
 * lrg_world3d_renderer_capture_probe:
 * @self: an #LrgWorld3DRenderer
 * @probe: the probe to capture
 * @list: (nullable): the scene to draw into the faces, or %NULL for the
 *   renderer's own list (the world the last render collected)
 * @environment: (nullable): the sky and image-based lighting the faces
 *   are lit by, or %NULL for the environment in effect (without any, the
 *   flat ambient over an empty background)
 * @error: return location for a #GError
 *
 * Captures one probe like lrg_world3d_renderer_capture_probes() does
 * (sky, then the lit opaque and cutout items of @list, six faces, then
 * the prefilter).  The probe does not have to be on any environment: the
 * editor captures its probe nodes this way, and a
 * #LrgReflectionProbeDrawFunc-based capture of your own can be replaced
 * by it.  Needs a window; call it outside BeginDrawing().
 *
 * Returns: %TRUE on success, else %FALSE with an %LRG_ENVIRONMENT_ERROR
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_capture_probe (LrgWorld3DRenderer  *self,
                                             LrgReflectionProbe  *probe,
                                             LrgRenderList       *list,
                                             LrgEnvironment      *environment,
                                             GError             **error);

/**
 * lrg_world3d_renderer_get_pass_time:
 * @self: an #LrgWorld3DRenderer
 * @pass: a pass
 *
 * The wall time the last render spent in @pass, in milliseconds, when
 * timing is on (see lrg_world3d_renderer_set_timing()); 0 otherwise.
 * With timing on each pass ends with a one-pixel read-back that waits
 * for the GPU, so the time includes the GPU work of the pass (which also
 * makes the frame slower: a profiling aid, not for shipping).
 *
 * Returns: milliseconds
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_world3d_renderer_get_pass_time (LrgWorld3DRenderer   *self,
                                            LrgWorld3DRenderPass  pass);

/**
 * lrg_world3d_renderer_set_timing:
 * @self: an #LrgWorld3DRenderer
 * @timing: whether to time each pass
 *
 * Turns per-pass timing on or off (default off); see
 * lrg_world3d_renderer_get_pass_time().
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_timing (LrgWorld3DRenderer *self,
                                      gboolean            timing);

/**
 * lrg_world3d_renderer_release:
 * @self: an #LrgWorld3DRenderer
 *
 * Frees every GPU resource (shaders, meshes, cached models and textures,
 * post images, shadow atlases, the static batch) and replaces the light
 * set.  Call it before CloseWindow().  Safe to call twice and without a
 * window (then only the bookkeeping is dropped); the next render
 * recreates what it needs.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_release (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_frame_capture:
 * @self: an #LrgWorld3DRenderer
 * @capture: (nullable) (transfer none): the capture to record into, or
 *   %NULL to detach
 *
 * Attaches a frame capture.  While it is armed, the next render records
 * every draw (pass, entity, mesh, material, shader, state).  While its
 * scrub is set, that render draws only calls 0..N.  The renderer keeps
 * a reference and installs itself as the capture's replay func.
 * Headless renders still record; replay needs a window.
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_frame_capture (LrgWorld3DRenderer *self,
                                             LrgFrameCapture    *capture);

/**
 * lrg_world3d_renderer_get_frame_capture:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the attached capture
 */
LRG_AVAILABLE_IN_ALL
LrgFrameCapture * lrg_world3d_renderer_get_frame_capture (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_is_depth_pass:
 * @self: an #LrgWorld3DRenderer
 *
 * Whether the renderer is completing the depth of a finished frame for an
 * effect that reads it (#LrgDepthOfField).  The draw function of an item
 * with %LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH asks this (the renderer is its
 * pass data) and then writes its depth and no colour.
 *
 * Returns: %TRUE inside that pass
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_is_depth_pass (LrgWorld3DRenderer *self);

/* --- Stills -------------------------------------------------------------- */

/**
 * lrg_world3d_renderer_capture_still:
 * @self: an #LrgWorld3DRenderer
 * @world: the world to draw
 * @camera: (nullable): the camera, or %NULL for the world's active camera
 * @width: the picture's width, 1 .. 65536
 * @height: the picture's height, 1 .. 65536; at most 536870911 pixels
 *   in all (23170 x 23170), and 16 bytes of memory for each
 * @samples: renders averaged per pixel, 1 .. 256: 1 is the picture an
 *   ordinary render gives, 16 has smooth edges
 * @tile_size: the largest side rendered at once in pixels, or 0 for 8192
 *   (or what the driver takes when that is less)
 * @error: return location for a #GError
 *
 * Renders one picture of any size, whatever the size of the window, which
 * may be hidden: with the renderer's flags, mode and post chain, and
 * nothing in the world moving on.
 *
 * With several samples the scene is rendered again and again, each time
 * moved by a part of a pixel, post chain included, and averaged. That
 * smooths everything, not only the outlines of meshes: highlights, shadow
 * edges, cutouts and the taps of screen-space effects.
 *
 * A picture larger than @tile_size is drawn in tiles that overlap by 128
 * pixels, or as far as the largest blur of an #LrgDepthOfField reaches
 * (at most a quarter of a tile), all with the shadows of the whole
 * picture. Of the post chain the tiles run what only exists on the GPU
 * and everything before it; what comes after runs on the finished picture
 * in memory (lrg_post_processor_apply_to_buffer()), so a vignette or a
 * wide bloom has no seams. That part gets the average of the samples, so with
 * a tonemap in it the edges of very bright things are harder than in one
 * tile. Screen-space reflections only find what lies in
 * the same tile. Prefer one tile while the graphics memory allows it.
 *
 * Do not call it between a renderer's own begin and end or from one of its
 * signals; it leaves the screen bound.
 *
 * Returns: (transfer full) (nullable): an RGBA8 image, opaque when the
 *   background colour is, or %NULL with @error set
 *   (%G_IO_ERROR_NOT_INITIALIZED without a window)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_world3d_renderer_capture_still (LrgWorld3DRenderer  *self,
                                               LrgWorld3D          *world,
                                               LrgCamera3D         *camera,
                                               guint                width,
                                               guint                height,
                                               guint                samples,
                                               guint                tile_size,
                                               GError             **error);

/**
 * lrg_world3d_renderer_capture_still_view:
 * @self: an #LrgWorld3DRenderer
 * @world: the world to draw
 * @view: the view; its width and height are the picture's
 * @samples: see lrg_world3d_renderer_capture_still()
 * @tile_size: see lrg_world3d_renderer_capture_still()
 * @error: return location for a #GError
 *
 * lrg_world3d_renderer_capture_still() from a view instead of a camera.
 *
 * Returns: (transfer full) (nullable): the image, or %NULL with @error set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_world3d_renderer_capture_still_view (LrgWorld3DRenderer    *self,
                                                    LrgWorld3D            *world,
                                                    const LrgWorld3DView  *view,
                                                    guint                  samples,
                                                    guint                  tile_size,
                                                    GError               **error);

/* ==========================================================================
 * Quality, cameras, history (0.34)
 * ========================================================================== */

/**
 * LrgRenderFeature:
 * @LRG_RENDER_FEATURE_HDR_LIGHTING: directional lights brighter than white
 * @LRG_RENDER_FEATURE_LAYERED_MATERIALS: clear coat, sheen, anisotropy,
 *   subsurface scattering
 * @LRG_RENDER_FEATURE_SOFT_SHADOWS: shadows that soften with the distance to
 *   the caster
 * @LRG_RENDER_FEATURE_CONTACT_SHADOWS: short shadows found on the screen
 * @LRG_RENDER_FEATURE_AMBIENT_OCCLUSION: SSAO or ground truth occlusion
 * @LRG_RENDER_FEATURE_INDIRECT_LIGHT: a bounce of light off what is on the
 *   screen
 * @LRG_RENDER_FEATURE_REFLECTIONS: reflections of what is on the screen
 * @LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING: the average over the frames
 * @LRG_RENDER_FEATURE_UPSCALING: drawing smaller than the picture
 * @LRG_RENDER_FEATURE_DEPTH_OF_FIELD: the lens of the camera
 * @LRG_RENDER_FEATURE_MOTION_BLUR: the shutter of the camera
 * @LRG_RENDER_FEATURE_AUTO_EXPOSURE: the exposure follows the scene
 * @LRG_RENDER_FEATURE_BLOOM: the quality's bloom
 * @LRG_RENDER_FEATURE_TONE_MAP: the quality's tone map
 * @LRG_RENDER_FEATURE_RAY_TRACING: reflections of what is not on the screen
 * @LRG_RENDER_FEATURE_GLASS: see-through materials with a transmission
 * @LRG_RENDER_FEATURE_WET_SURFACES: wetness, puddles and drops of an
 *   #LrgWetWeather (the rain itself needs no quality)
 *
 * What an #LrgRenderQuality or a camera can ask of a frame, see
 * lrg_world3d_renderer_get_feature().
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_RENDER_FEATURE_HDR_LIGHTING,
	LRG_RENDER_FEATURE_LAYERED_MATERIALS,
	LRG_RENDER_FEATURE_SOFT_SHADOWS,
	LRG_RENDER_FEATURE_CONTACT_SHADOWS,
	LRG_RENDER_FEATURE_AMBIENT_OCCLUSION,
	LRG_RENDER_FEATURE_INDIRECT_LIGHT,
	LRG_RENDER_FEATURE_REFLECTIONS,
	LRG_RENDER_FEATURE_TEMPORAL_ANTIALIASING,
	LRG_RENDER_FEATURE_UPSCALING,
	LRG_RENDER_FEATURE_DEPTH_OF_FIELD,
	LRG_RENDER_FEATURE_MOTION_BLUR,
	LRG_RENDER_FEATURE_AUTO_EXPOSURE,
	LRG_RENDER_FEATURE_BLOOM,
	LRG_RENDER_FEATURE_TONE_MAP,
	LRG_RENDER_FEATURE_RAY_TRACING,
	LRG_RENDER_FEATURE_GLASS,
	LRG_RENDER_FEATURE_WET_SURFACES
} LrgRenderFeature;

/**
 * LRG_RENDER_FEATURE_COUNT:
 *
 * The number of #LrgRenderFeature values.
 *
 * Since: 0.34
 */
#define LRG_RENDER_FEATURE_COUNT (17)

/**
 * lrg_render_feature_get_type:
 *
 * Returns: the #GType of #LrgRenderFeature
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_render_feature_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RENDER_FEATURE (lrg_render_feature_get_type ())

/**
 * lrg_world3d_renderer_set_quality:
 * @self: an #LrgWorld3DRenderer
 * @quality: (nullable): how good the frames look, or %NULL for what the
 *   world's environment asks for (lrg_environment_set_render_quality()),
 *   else nothing beyond the renderer's own settings
 *
 * The one call that turns photoreal rendering on. The object stays
 * connected: a property set on it counts from the next frame. Without a
 * quality (or with an unchanged %LRG_RENDER_QUALITY_LEVEL_OFF) frames are
 * the same to the pixel as they always were.
 *
 * %LRG_WORLD3D_RENDER_FLAG_POST has no say in it: that flag switches the
 * game's own post stack or processor, which runs after the quality's
 * effects. A bloom or tone map found there takes the place of the
 * quality's. While a quality is in force the shadow renderer has its
 * resolution, cascades, filter and strength from it; its own come back
 * afterwards.
 *
 * Works for lit views. In an orthographic view what needs the depth of the
 * screen stays off; lrg_world3d_renderer_get_feature() says so.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_quality (LrgWorld3DRenderer *self,
                                       LrgRenderQuality   *quality);

/**
 * lrg_world3d_renderer_get_quality:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): what
 *   lrg_world3d_renderer_set_quality() set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_world3d_renderer_get_quality (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_active_quality:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the quality of the last frame: the
 *   renderer's, else its environment's
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRenderQuality * lrg_world3d_renderer_get_active_quality (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_get_feature:
 * @self: an #LrgWorld3DRenderer
 * @feature: a feature
 * @why: (out) (optional) (nullable) (transfer none): why it did not run
 *   ("not asked for", "an orthographic view", "the driver cannot draw into
 *   half-float textures", ...), %NULL when it did
 *
 * Whether the last frame had a feature. What a driver cannot do switches
 * itself off, and this says so.
 *
 * Returns: %TRUE when it ran
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_feature (LrgWorld3DRenderer  *self,
                                           LrgRenderFeature     feature,
                                           const gchar        **why);

/**
 * lrg_world3d_renderer_set_camera_shot:
 * @self: an #LrgWorld3DRenderer
 * @shot: (nullable): a camera with lens, shutter and exposure, or %NULL to
 *   go back to the camera the game draws with
 *
 * Draws the next frames of lrg_world3d_renderer_render() and
 * lrg_world3d_renderer_render_view() through @shot instead of the camera or
 * view they are given: its place, field of view, clip planes, cull mask,
 * depth of field, motion blur and exposure. Only the size of the picture
 * stays the caller's. This is how a cutscene takes over a running game:
 * set the shot of the moment every frame, and %NULL when it ends. The shot
 * is copied.
 *
 * Call lrg_world3d_renderer_reset_history() with the first shot after a
 * cut. Taken for a cut anyway are a camera that turns by more than 40
 * degrees or changes its field of view by half between two frames, and a
 * first shot, or a first frame after %NULL, more than a metre
 * (#LrgCameraShot.meters_per_unit) from where the camera was. A shot that
 * starts at the game's camera and moves away from it is none.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_camera_shot (LrgWorld3DRenderer  *self,
                                           const LrgCameraShot *shot);

/**
 * lrg_world3d_renderer_get_camera_shot:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: (transfer none) (nullable): the shot in force, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgCameraShot * lrg_world3d_renderer_get_camera_shot (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_physical_camera:
 * @self: an #LrgWorld3DRenderer
 * @enabled: whether lens, shutter and exposure are drawn
 *
 * Whether lrg_world3d_renderer_render() draws the depth of field, motion
 * blur and exposure of the #LrgPhysicalCamera beside the camera's
 * #LrgCameraComponent (the default). A camera without one is not affected.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_physical_camera (LrgWorld3DRenderer *self,
                                               gboolean            enabled);

/**
 * lrg_world3d_renderer_get_physical_camera:
 * @self: an #LrgWorld3DRenderer
 *
 * Returns: whether physical cameras are drawn as such
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_world3d_renderer_get_physical_camera (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_reset_history:
 * @self: an #LrgWorld3DRenderer
 *
 * Tells the renderer that the next frame has nothing to do with the one
 * before: a cut, a teleport, a loaded level. The average over the frames,
 * the motion blur and the adaptation of the exposure start over. Where
 * light from the screen is on, that frame is drawn twice, so that it has
 * its reflections at once.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_reset_history (LrgWorld3DRenderer *self);

/**
 * lrg_world3d_renderer_set_history_id:
 * @self: an #LrgWorld3DRenderer
 * @id: a number of your choice, 0 at first (the two largest are taken)
 *
 * Names the picture the next frames continue. A renderer that draws several
 * pictures a frame (split screen, a mirror, a map) gives each its number
 * before drawing it, so that each is averaged with its own past. Every
 * number keeps its own textures until it was not drawn for some 1000
 * pictures or until lrg_world3d_renderer_release().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_history_id (LrgWorld3DRenderer *self,
                                          guint               id);

/**
 * lrg_world3d_renderer_set_frame_time:
 * @self: an #LrgWorld3DRenderer
 * @milliseconds: how long the last frame took, or 0 to use the window's
 *
 * What the dynamic resolution and the adaptation of the exposure go by.
 * The window's frame time includes the wait for the display; a game that
 * measures its own work can say so here. Stays set.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_set_frame_time (LrgWorld3DRenderer *self,
                                          gfloat              milliseconds);

/**
 * lrg_world3d_renderer_get_render_size:
 * @self: an #LrgWorld3DRenderer
 * @width: (out) (optional): pixels across
 * @height: (out) (optional): pixels down
 *
 * The size the last frame's scene was drawn at, which is smaller than the
 * picture with #LrgRenderQuality:render-scale or
 * #LrgRenderQuality:dynamic-resolution.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_renderer_get_render_size (LrgWorld3DRenderer *self,
                                           gint               *width,
                                           gint               *height);

/**
 * lrg_world3d_renderer_get_exposure:
 * @self: an #LrgWorld3DRenderer
 *
 * The stops the last picture was brightened by, automatic and asked for
 * together. Waits for the GPU: for tests and tools, not every frame. On
 * OpenGL ES the automatic part cannot be read back and is left out.
 *
 * Returns: stops
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_world3d_renderer_get_exposure (LrgWorld3DRenderer *self);

G_END_DECLS
