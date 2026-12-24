/* lrg-cinematic-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCinematicRenderer: films an #LrgSequence in an #LrgWorld3D.
 *
 * It plays the sequence on a clock of its own, draws every frame through
 * an #LrgFrameRenderer and hands the pictures to a reel exporter
 * (#LrgReelExporter): an image sequence, a GIF or a video.  The sequence
 * decides which camera shows; the camera's #LrgPhysicalCamera gives the
 * lens, the shutter (motion blur) and the exposure.
 *
 * One frame is the average of motion-samples x lens-samples pictures.  The
 * motion samples are spread over the time the shutter is open, starting at
 * the frame's own time, and the world really moves between them.
 *
 * The result does not depend on the machine's speed or on which frames are
 * drawn: the world always takes the same steps from the start of the
 * sequence, also through frames that are skipped (a range that starts
 * later, a resumed image sequence).  It moves the world for good: load a
 * fresh one for another take when the world simulates.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"
#include "../animation/lrg-sequence.h"
#include "../animation/lrg-sequence-player.h"
#include "../audio/lrg-wave-data.h"
#include "../photomode/lrg-photo-look.h"
#include "../reel/lrg-reel-exporter.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-camera-shot.h"
#include "lrg-frame-renderer.h"

G_BEGIN_DECLS

/**
 * LRG_CINEMATIC_ERROR:
 *
 * Error domain of #LrgCinematicRenderer and the frame renderers.
 *
 * Since: 0.34
 */
#define LRG_CINEMATIC_ERROR (lrg_cinematic_error_quark ())

/**
 * lrg_cinematic_error_quark:
 *
 * Returns: the #GQuark of the #LRG_CINEMATIC_ERROR domain
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GQuark lrg_cinematic_error_quark (void);

/**
 * LrgCinematicError:
 * @LRG_CINEMATIC_ERROR_RENDER: the frame renderer could not draw
 * @LRG_CINEMATIC_ERROR_NO_CAMERA: neither the sequence, the settings nor
 *   the world names a camera for a frame
 * @LRG_CINEMATIC_ERROR_RANGE: there is no frame in the range
 * @LRG_CINEMATIC_ERROR_RESUME: the frames in the directory were made with
 *   other settings, or are of unknown origin
 * @LRG_CINEMATIC_ERROR_AUDIO: a sound of the sequence could not be found or
 *   read
 * @LRG_CINEMATIC_ERROR_FORMAT: no exporter for a file name, or a pattern
 *   that is not a file name with one frame number
 *
 * Error codes of the #LRG_CINEMATIC_ERROR domain.  Exporter failures keep
 * their own domain; a cancelled render is %G_IO_ERROR_CANCELLED.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CINEMATIC_ERROR_RENDER,
	LRG_CINEMATIC_ERROR_NO_CAMERA,
	LRG_CINEMATIC_ERROR_RANGE,
	LRG_CINEMATIC_ERROR_RESUME,
	LRG_CINEMATIC_ERROR_AUDIO,
	LRG_CINEMATIC_ERROR_FORMAT
} LrgCinematicError;

/**
 * LRG_CINEMATIC_STAMP_NAME:
 *
 * The file lrg_cinematic_renderer_render_images() leaves beside the frames
 * to recognise the settings they were made with.
 *
 * Since: 0.34
 */
#define LRG_CINEMATIC_STAMP_NAME "cinematic.ini"

#define LRG_TYPE_CINEMATIC_RENDERER (lrg_cinematic_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCinematicRenderer, lrg_cinematic_renderer, LRG, CINEMATIC_RENDERER, GObject)

/**
 * lrg_cinematic_renderer_new:
 * @world: the world the sequence plays in
 * @sequence: the sequence to film
 * @renderer: what draws the pictures
 *
 * Creates a renderer for 1280 x 720 pictures at the sequence's own frame
 * rate, over its whole length, with one sample per frame.
 *
 * Returns: (transfer full): a new #LrgCinematicRenderer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCinematicRenderer * lrg_cinematic_renderer_new (LrgWorld3D       *world,
                                                   LrgSequence      *sequence,
                                                   LrgFrameRenderer *renderer);

/**
 * lrg_cinematic_renderer_get_player:
 * @self: an #LrgCinematicRenderer
 *
 * The player that drives the world.  Connect to its events, bind
 * skeletons and clips or override bindings on it before rendering; leave
 * its playhead alone.  It never starts sounds.
 *
 * Returns: (transfer none): the player
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSequencePlayer * lrg_cinematic_renderer_get_player (LrgCinematicRenderer *self);

/**
 * lrg_cinematic_renderer_get_frame_renderer:
 * @self: an #LrgCinematicRenderer
 *
 * Returns: (transfer none): what draws the pictures
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFrameRenderer * lrg_cinematic_renderer_get_frame_renderer (LrgCinematicRenderer *self);

/**
 * lrg_cinematic_renderer_set_size:
 * @self: an #LrgCinematicRenderer
 * @width: picture width in pixels (1 .. 16384)
 * @height: picture height in pixels (1 .. 16384)
 *
 * Sets the size of the pictures.  Most video encoders need even numbers.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_size (LrgCinematicRenderer *self,
                                      gint                  width,
                                      gint                  height);

/**
 * lrg_cinematic_renderer_get_size:
 * @self: an #LrgCinematicRenderer
 * @out_width: (out) (optional): the width
 * @out_height: (out) (optional): the height
 *
 * Gets the size of the pictures.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_get_size (LrgCinematicRenderer *self,
                                      gint                 *out_width,
                                      gint                 *out_height);

/**
 * lrg_cinematic_renderer_set_fps:
 * @self: an #LrgCinematicRenderer
 * @fps: frames per second, or 0 for the sequence's
 *
 * Sets the frame rate.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_fps (LrgCinematicRenderer *self,
                                     gdouble               fps);

/**
 * lrg_cinematic_renderer_get_fps:
 * @self: an #LrgCinematicRenderer
 *
 * Returns: the frame rate used
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cinematic_renderer_get_fps (LrgCinematicRenderer *self);

/**
 * lrg_cinematic_renderer_set_range:
 * @self: an #LrgCinematicRenderer
 * @start: the first time to film, in seconds
 * @end: where to stop, or 0 for the end of the sequence
 *
 * Films a part.  Frame numbers and times stay those of the whole, so
 * parts rendered separately fit together.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_range (LrgCinematicRenderer *self,
                                       gdouble               start,
                                       gdouble               end);

/**
 * lrg_cinematic_renderer_get_frames:
 * @self: an #LrgCinematicRenderer
 * @out_first: (out) (optional): the number of the first frame of the range
 *
 * Returns: how many frames the range has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cinematic_renderer_get_frames (LrgCinematicRenderer *self,
                                         guint                *out_first);

/**
 * lrg_cinematic_renderer_set_samples:
 * @self: an #LrgCinematicRenderer
 * @motion: moments per frame while the shutter is open (1: no motion
 *   blur; 16 is smooth for ordinary movement)
 * @lens: pictures per moment, for depth of field and antialiasing (1
 *   unless something in the shot holds still for the camera to see)
 *
 * Sets the quality; a frame costs @motion x @lens pictures.  A shot whose
 * shutter angle is 0 takes one moment whatever @motion is.  Lens positions
 * differ in every picture, so motion samples smooth depth of field too.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_samples (LrgCinematicRenderer *self,
                                         guint                 motion,
                                         guint                 lens);

/**
 * lrg_cinematic_renderer_set_camera:
 * @self: an #LrgCinematicRenderer
 * @camera: (nullable): a camera entity, or %NULL for the world's active
 *   camera
 *
 * Sets the camera for the times the sequence has no camera cut for.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_camera (LrgCinematicRenderer *self,
                                        LrgEntity3D          *camera);

/**
 * lrg_cinematic_renderer_set_look:
 * @self: an #LrgCinematicRenderer
 * @look: (nullable): a film look, or %NULL for none
 *
 * Grades every picture with an #LrgPhotoLook: a preset, a lookup table,
 * vignette, and grain that differs from frame to frame.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_set_look (LrgCinematicRenderer *self,
                                      LrgPhotoLook         *look);

/**
 * lrg_cinematic_renderer_get_look:
 * @self: an #LrgCinematicRenderer
 *
 * Returns: (transfer none) (nullable): the film look
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPhotoLook * lrg_cinematic_renderer_get_look (LrgCinematicRenderer *self);

/**
 * lrg_cinematic_renderer_get_picture_rect:
 * @self: an #LrgCinematicRenderer
 * @out: (out caller-allocates): the open part of the picture, in pixels
 *
 * What #LrgCinematicRenderer:letterbox leaves open: the whole picture
 * without it, else the largest centred rectangle of that aspect.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cinematic_renderer_get_picture_rect (LrgCinematicRenderer *self,
                                              GrlRectangle         *out);

/* --- Rendering ----------------------------------------------------------- */

/**
 * lrg_cinematic_renderer_render:
 * @self: an #LrgCinematicRenderer
 * @exporter: where the pictures go
 * @cancellable: (nullable): stops the render between pictures
 * @error: return location for a #GError
 *
 * Films the range into @exporter.  An #LrgReelVideoExporter without sound
 * set also gets the sequence's (lrg_cinematic_renderer_mix_audio()).  After
 * a failure or a cancel the exporter is still finished, so what was written
 * is a readable, shorter film.
 *
 * Returns: %TRUE when every frame was written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_render (LrgCinematicRenderer  *self,
                                        LrgReelExporter       *exporter,
                                        GCancellable          *cancellable,
                                        GError               **error);

/**
 * lrg_cinematic_renderer_render_images:
 * @self: an #LrgCinematicRenderer
 * @dir: (type filename): the directory, created when missing
 * @pattern: the file name without extension, with one printf place for the
 *   frame number, such as "frame_%05d"
 * @format: the image format
 * @resume: whether to keep the frames that are already there
 * @cancellable: (nullable): stops the render between pictures
 * @error: return location for a #GError
 *
 * Films the range as one image per frame, numbered by their place in the
 * whole sequence.  Without @resume, pictures of the range that are already
 * there are deleted and drawn anew.
 *
 * With @resume, frames that exist and can be read are not drawn again,
 * except the last one written, which an interruption may have cut short,
 * and those older than the settings file, which another film left behind.
 * The directory remembers the settings (%LRG_CINEMATIC_STAMP_NAME: size,
 * frame rate, samples, the sequence and those it plays, the look with its
 * lookup table, the properties of the frame renderer and of the objects it
 * holds); frames made with others fail with
 * %LRG_CINEMATIC_ERROR_RESUME instead of being mixed in.  Changes to the
 * world or its assets cannot be noticed.
 *
 * Returns: %TRUE when every frame of the range is there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_render_images (LrgCinematicRenderer  *self,
                                               const gchar           *dir,
                                               const gchar           *pattern,
                                               LrgReelImageFormat     format,
                                               gboolean               resume,
                                               GCancellable          *cancellable,
                                               GError               **error);

/**
 * lrg_cinematic_renderer_render_file:
 * @self: an #LrgCinematicRenderer
 * @path: (type filename): the file to write
 * @cancellable: (nullable): stops the render between pictures
 * @error: return location for a #GError
 *
 * Films the range into the kind of file @path's extension names: .gif, .mp4
 * (H.264), .webm (VP9) or .mov (ProRes).  Video needs the ffmpeg program.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_render_file (LrgCinematicRenderer  *self,
                                             const gchar           *path,
                                             GCancellable          *cancellable,
                                             GError               **error);

/**
 * lrg_cinematic_renderer_render_still:
 * @self: an #LrgCinematicRenderer
 * @frame: a frame number of the whole sequence, whatever the range
 * @error: return location for a #GError
 *
 * Draws one frame, exactly as a render of everything would.  The world is
 * stepped there from the start of the sequence.  A frame after the last
 * one is %LRG_CINEMATIC_ERROR_RANGE.
 *
 * Returns: (transfer full) (nullable): the picture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_cinematic_renderer_render_still (LrgCinematicRenderer  *self,
                                                guint                  frame,
                                                GError               **error);

/**
 * lrg_cinematic_renderer_mix_audio:
 * @self: an #LrgCinematicRenderer
 * @sample_rate: samples per second
 * @channels: 1 or 2
 * @error: return location for a #GError
 *
 * Mixes the sounds of the sequence's audio tracks for the range.  Files are
 * looked for beside #LrgCinematicRenderer:asset-dir, then beside the
 * sequence; "bank:sound" in the default #LrgAudioManager's banks.  Sounds
 * of the world itself (audio sources a component starts) and their
 * distance to the camera are not part of it.
 *
 * Returns: (transfer full) (nullable): the mix; %NULL without @error when
 *   the range has no sound
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWaveData * lrg_cinematic_renderer_mix_audio (LrgCinematicRenderer  *self,
                                                guint                  sample_rate,
                                                guint                  channels,
                                                GError               **error);

/* --- Frame by frame ------------------------------------------------------ */

/**
 * lrg_cinematic_renderer_begin:
 * @self: an #LrgCinematicRenderer
 * @exporter: (nullable): where the pictures go, or %NULL to only show them
 *   in #LrgCinematicRenderer::frame-rendered
 * @error: return location for a #GError
 *
 * Starts a render that an application drives itself, one frame per
 * lrg_cinematic_renderer_step(), to stay responsive.  The settings are
 * fixed until lrg_cinematic_renderer_finish().
 *
 * Returns: %TRUE on success; on failure there is nothing to finish
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_begin (LrgCinematicRenderer  *self,
                                       LrgReelExporter       *exporter,
                                       GError               **error);

/**
 * lrg_cinematic_renderer_step:
 * @self: an #LrgCinematicRenderer
 * @error: return location for a #GError
 *
 * Draws and exports the next frame of the range.
 *
 * Returns: %TRUE when there are more frames, %FALSE after the last one or,
 *   with @error set, on failure
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_step (LrgCinematicRenderer  *self,
                                      GError               **error);

/**
 * lrg_cinematic_renderer_finish:
 * @self: an #LrgCinematicRenderer
 * @error: return location for a #GError
 *
 * Ends a render, finished or not: closes the exporter, gives the world its
 * camera back.  Called from a signal handler it stops the render, which
 * then fails with %G_IO_ERROR_CANCELLED.
 *
 * Returns: %FALSE when the exporter failed to finish
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_finish (LrgCinematicRenderer  *self,
                                        GError               **error);

/**
 * lrg_cinematic_renderer_get_shot:
 * @self: an #LrgCinematicRenderer
 * @out: (out caller-allocates): the shot
 *
 * The camera the sequence shows where its playhead is, blends included,
 * for these settings' picture.
 *
 * Returns: %FALSE without a camera
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cinematic_renderer_get_shot (LrgCinematicRenderer *self,
                                          LrgCameraShot        *out);

G_END_DECLS
