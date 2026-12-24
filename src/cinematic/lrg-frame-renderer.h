/* lrg-frame-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFrameRenderer: the interface between a film (#LrgCinematicRenderer)
 * and whatever draws its pictures.
 *
 * The film owns time: it moves the world and the camera, averages the
 * samples of a frame, grades and writes it.  A frame renderer only answers
 * "what does this world look like through this shot, now?".
 *
 * Writing one
 * -----------
 * - render() draws the world as it is at the call.  The film moves it
 *   between calls, so keep nothing derived from the world (acceleration
 *   structures, vertex data) from one call to the next unless you can tell
 *   it is unchanged.  Calls with the same @time in their sample see the
 *   same world: only @index differs, so a structure built for the first
 *   may serve the rest of that moment.
 * - The result is linear light, RGB, rows from the top, 1.0 being the
 *   white of the finished picture.  It may exceed 1 (it is averaged before
 *   it is clamped).  A renderer with scene-referred light applies its own
 *   tone curve.
 * - Exposure is the renderer's: multiply linear light by 2 to the power of
 *   #LrgCameraShot.exposure, before a tone curve if there is one.
 * - A frame is the plain average of @count samples.  One sample must be a
 *   complete picture.  A renderer that takes many rays per call (a path
 *   tracer) divides its budget by @count, seeds its random numbers from
 *   @frame and @index, and may choose its own lens and pixel positions; one
 *   that draws a single view per call uses the sample's.
 * - The same world, shot and sample give the same pixels: no clock, no
 *   global random state.
 * - Settings are #GObject properties.  An image sequence remembers their
 *   values, so that a resumed render cannot mix two qualities.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-hdr-image.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-camera-shot.h"

G_BEGIN_DECLS

typedef struct _LrgFrameSample LrgFrameSample;

/**
 * LrgFrameSample:
 * @frame: the frame's number, from 0 at the start of the sequence
 * @index: this sample's number in the frame, 0 .. @count - 1
 * @count: how many samples are averaged into the frame
 * @time: the sequence time the world is at, in seconds
 * @lens_x: a point on the unit disc of the lens for this sample, right
 * @lens_y: the same, up
 * @pixel_x: a shift within the pixel for this sample, -0.5 .. 0.5, right
 * @pixel_y: the same, down
 *
 * Which part of a frame is being drawn.  With one sample the lens and
 * pixel positions are 0 (the centre).
 *
 * Since: 0.34
 */
struct _LrgFrameSample
{
	guint   frame;
	guint   index;
	guint   count;
	gdouble time;
	gfloat  lens_x;
	gfloat  lens_y;
	gfloat  pixel_x;
	gfloat  pixel_y;

	/*< private >*/
	gpointer _reserved[4];
};

/**
 * lrg_frame_sample_init:
 * @sample: (out caller-allocates): the sample to fill
 * @frame: the frame's number
 * @index: the sample's number
 * @count: the number of samples of the frame (at least 1)
 * @time: the sequence time
 *
 * Fills @sample, spreading the lens and pixel positions of a frame's
 * samples evenly (a fixed low-discrepancy sequence, the same in every
 * frame, so still parts of a picture do not shimmer).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_frame_sample_init (LrgFrameSample *sample,
                            guint           frame,
                            guint           index,
                            guint           count,
                            gdouble         time);

#define LRG_TYPE_FRAME_RENDERER (lrg_frame_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgFrameRenderer, lrg_frame_renderer, LRG, FRAME_RENDERER, GObject)

/**
 * LrgFrameRendererInterface:
 * @parent_iface: the parent interface
 * @begin: (nullable): gets ready for pictures of a size: targets, buffers,
 *   checks.  Called once before a run of render() calls
 * @render: draws one sample into an image of the size begin() was given,
 *   replacing its contents
 * @end: (nullable): the run is over (also after an error): free what
 *   begin() made
 *
 * What a frame renderer implements.  See the notes at the top of this
 * header for what render() must keep to.
 *
 * Since: 0.34
 */
struct _LrgFrameRendererInterface
{
	GTypeInterface parent_iface;

	gboolean (*begin)  (LrgFrameRenderer      *self,
	                    gint                   width,
	                    gint                   height,
	                    GError               **error);
	gboolean (*render) (LrgFrameRenderer      *self,
	                    LrgWorld3D            *world,
	                    const LrgCameraShot   *shot,
	                    const LrgFrameSample  *sample,
	                    LrgHdrImage           *out,
	                    GError               **error);
	void     (*end)    (LrgFrameRenderer      *self);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_frame_renderer_begin:
 * @self: an #LrgFrameRenderer
 * @width: picture width in pixels
 * @height: picture height in pixels
 * @error: return location for a #GError
 *
 * Gets ready to draw pictures of a size.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_frame_renderer_begin (LrgFrameRenderer  *self,
                                   gint               width,
                                   gint               height,
                                   GError           **error);

/**
 * lrg_frame_renderer_render:
 * @self: an #LrgFrameRenderer
 * @world: the world to draw, as it is now
 * @shot: the camera
 * @sample: which sample of which frame
 * @out: the image to write, linear RGB, of begin()'s size
 * @error: return location for a #GError
 *
 * Draws one sample of a frame.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_frame_renderer_render (LrgFrameRenderer      *self,
                                    LrgWorld3D            *world,
                                    const LrgCameraShot   *shot,
                                    const LrgFrameSample  *sample,
                                    LrgHdrImage           *out,
                                    GError               **error);

/**
 * lrg_frame_renderer_end:
 * @self: an #LrgFrameRenderer
 *
 * Ends a run started with lrg_frame_renderer_begin().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_frame_renderer_end (LrgFrameRenderer *self);

G_END_DECLS
