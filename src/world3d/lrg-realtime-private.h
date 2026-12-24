/* lrg-realtime-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The passes behind #LrgRenderQuality and the camera shots of
 * #LrgWorld3DRenderer: what a frame does (LrgRealtimeFrame), the history
 * each view keeps, velocity, light from the screen, temporal antialiasing
 * and upscaling, lens, shutter and exposure.
 *
 * One frame, called by the renderer:
 *
 *   plan      which of it runs, and why the rest does not; the size drawn at
 *   matrices  shifts the projection by a part of a pixel, remembers it
 *   velocity  from the prepass depth and the camera, then every item that
 *             moved or deforms
 *   screen    indirect light and occlusion, contact shadows -> LrgScreenLight
 *   rays      what smooth surfaces reflect, through an LrgRayScene, into the
 *             same LrgScreenLight
 *   (the colour passes)
 *   finish    average with the frames before, depth of field, motion blur,
 *             exposure, bloom and tone map
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include <glib-object.h>
#include <raylib.h>
#include "lrg-render-quality-private.h"
#include "lrg-world3d-renderer.h"
#include "../cinematic/lrg-camera-shot.h"
#include "../graphics/lrg-depth-prepass.h"
#include "../graphics/lrg-screen-light-private.h"
#include "../graphics/lrg-ray-scene-private.h"
#include "../postprocess/lrg-post-processor.h"

G_BEGIN_DECLS

typedef struct _LrgRealtime LrgRealtime;

/* What one frame does. */
typedef struct
{
	gboolean     active;                  /* any of it runs */
	const gchar *why[LRG_RENDER_FEATURE_COUNT];   /* NULL: runs */
	gboolean     image;                   /* the scene goes into an image of ours */
	gboolean     prepass;                 /* needs depth and normals */
	gboolean     velocity;
	gboolean     history;                 /* reads the picture before */
	gint         width;                   /* drawn at */
	gint         height;
	gint         out_width;               /* shown at */
	gint         out_height;
	gfloat       shutter;                 /* share of the frame it is open */
	gfloat       exposure;                /* stops asked for by camera and quality */
	gboolean     lens;
	LrgCameraShot shot;                   /* valid when lens */
} LrgRealtimeFrame;

/* Everything the plan depends on. */
typedef struct
{
	LrgRenderQuality    *quality;         /* or NULL */
	const LrgCameraShot *shot;            /* or NULL: a plain camera */
	gconstpointer        camera;          /* identity only: another one is a cut; or NULL */
	LrgPostProcessor    *post;            /* the game's own chain, or NULL */
	gint                 width;
	gint                 height;
	gboolean             lit;
	gboolean             perspective;
	gboolean             still;           /* a part of a still or one of many averaged views */
	gboolean             plain;           /* must be drawn into the target itself */
	gboolean             gpu;
	gboolean             units;           /* the lit shader has texture units for the screen's light */
	const gchar         *no_rays;         /* why the driver cannot trace rays, or NULL */
	gboolean             replay;          /* the frame debugger draws the last frame again */
	gboolean             priming;         /* draws only the picture before a first frame */
	gboolean             primed;          /* that picture was just drawn */
	gfloat               frame_time;      /* seconds since the last frame */
} LrgRealtimeInput;

G_GNUC_INTERNAL
LrgRealtime * _lrg_realtime_new (void);
G_GNUC_INTERNAL
void _lrg_realtime_free (LrgRealtime *self);

/* Frees the GPU objects (@gl: the context lives) and all history. */
G_GNUC_INTERNAL
void _lrg_realtime_release (LrgRealtime *self,
                            gboolean     gl);

/* Selects whose history the next frames use. */
G_GNUC_INTERNAL
void _lrg_realtime_set_view (LrgRealtime *self,
                             guint        id);
/* The next frame of the view starts without history. */
G_GNUC_INTERNAL
void _lrg_realtime_reset (LrgRealtime *self);

G_GNUC_INTERNAL
void _lrg_realtime_plan (LrgRealtime            *self,
                         const LrgRealtimeInput *input,
                         LrgRealtimeFrame       *out);

/* Whether the planned frame reads a picture that is not there yet. */
G_GNUC_INTERNAL
gboolean _lrg_realtime_needs_priming (LrgRealtime            *self,
                                      const LrgRealtimeFrame *frame,
                                      const gfloat           *view,
                                      const gfloat           *proj);

/* The camera of every view was exchanged for another one: the next frame is
 * a cut if its eye is further than @distance from where the last one was,
 * else the picture goes on. */
G_GNUC_INTERNAL
void _lrg_realtime_switched (LrgRealtime *self,
                             gfloat       distance);

/* @proj is shifted in place. */
G_GNUC_INTERNAL
void _lrg_realtime_matrices (LrgRealtime            *self,
                             const LrgRealtimeFrame *frame,
                             const gfloat           *view,
                             gfloat                 *proj);

/* The frame number the noise of this frame turns with (0: it stands still). */
G_GNUC_INTERNAL
guint _lrg_realtime_noise_frame (LrgRealtime *self);

/* The camera's part of the velocity; items may be drawn until _end(). */
G_GNUC_INTERNAL
gboolean _lrg_realtime_velocity_begin (LrgRealtime     *self,
                                       LrgDepthPrepass *prepass);
/* Remembers where a mesh is and draws its velocity when it was elsewhere
 * (or @deforms: when its vertices were).  @key: the same for the same mesh
 * of the same thing every frame.  Returns whether it was drawn. */
G_GNUC_INTERNAL
gboolean _lrg_realtime_velocity_mesh (LrgRealtime *self,
                                      guint64      key,
                                      const Mesh  *mesh,
                                      Matrix       world,
                                      gboolean     deforms);
/* The same for vertices the GPU places itself: @positions are where they
 * are now. */
G_GNUC_INTERNAL
gboolean _lrg_realtime_velocity_posed (LrgRealtime  *self,
                                       guint64       key,
                                       const Mesh   *mesh,
                                       const gfloat *positions,
                                       Matrix        world);
G_GNUC_INTERNAL
void _lrg_realtime_velocity_end (LrgRealtime *self);

/* Occlusion, bounced light, contact shadows; fills @out for the lit shader.
 * @sun: the way the sun shines, or NULL.  Returns the passes drawn. */
G_GNUC_INTERNAL
guint _lrg_realtime_screen (LrgRealtime      *self,
                            LrgDepthPrepass  *prepass,
                            const gfloat     *sun,
                            LrgScreenLight   *out);

/* Reflections with rays, after _screen(): _begin() binds the target that takes
 * what reflects and returns the program (of the lit library, its lights
 * bound) to draw the smooth things with, solid ones first, or NULL; _end()
 * traces and changes @out for the lit shader.  Returns the passes drawn. */
G_GNUC_INTERNAL
GrlShader * _lrg_realtime_rays_begin (LrgRealtime     *self,
                                      LrgDepthPrepass *prepass,
                                      LrgLightSet     *lights);
G_GNUC_INTERNAL
guint _lrg_realtime_rays_end (LrgRealtime    *self,
                              LrgRayScene    *scene,
                              LrgLightSet    *lights,
                              LrgScreenLight *out);
/* Draws where this frame's reflections come from over the bound target. */
G_GNUC_INTERNAL
void _lrg_realtime_rays_show (LrgRealtime *self);

/* Keeps the scene as it is in @fbo now.  What is drawn after it moves without
 * a velocity (particles): the average takes those pixels as they are.  Only
 * the first call of a frame counts.  Leaves the framebuffers unbound. */
G_GNUC_INTERNAL
void _lrg_realtime_keep_solid (LrgRealtime *self,
                               guint        fbo);

/* Copies the pixels @rect (left, bottom, right, top; NULL: none) of the scene
 * in @fbo to where glass finds what is behind it, with mipmaps when it is
 * @blurred.  Returns the texture and in @levels its coarsest useful mip level.
 * Leaves the framebuffers unbound. */
G_GNUC_INTERNAL
guint _lrg_realtime_glass_behind (LrgRealtime *self,
                                  guint        fbo,
                                  const gint  *rect,
                                  gboolean     blurred,
                                  gint        *levels);

/* From the finished scene to the picture before the game's own chain:
 * returns its texture (out_width x out_height, or the scene's own). */
G_GNUC_INTERNAL
guint _lrg_realtime_resolve (LrgRealtime *self,
                             guint        color_texture);
G_GNUC_INTERNAL
guint _lrg_realtime_finish (LrgRealtime *self,
                            guint        picture,
                            guint        depth_texture);

/* Reads the exposure in use back from the GPU, in stops. */
G_GNUC_INTERNAL
gfloat _lrg_realtime_read_exposure (LrgRealtime *self);

/* One step of the dynamic resolution: the share of the picture's size to
 * draw at after a frame of @ms milliseconds.  Goes down after a few slow
 * frames at once by what is missing, up one step after two seconds
 * without one, and waits twice as long when that was too much. */
typedef struct
{
	gfloat scale;
	guint  slow;
	guint  good;
	guint  wait;
	guint  since_up;
} LrgResolutionControl;

G_GNUC_INTERNAL
gfloat _lrg_resolution_control (LrgResolutionControl *control,
                                gfloat                ms,
                                gfloat                target,
                                gfloat                low,
                                gfloat                high);

G_END_DECLS
