/* lrg-frame-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFrameRenderer: the interface's plumbing and the sample pattern.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-frame-renderer.h"

/* The R2 sequence (Roberts): the plastic number to the powers -1 and -2 */
#define R2_X (0.7548776662466927)
#define R2_Y (0.5698402909980532)

G_DEFINE_INTERFACE (LrgFrameRenderer, lrg_frame_renderer, G_TYPE_OBJECT)

static void
lrg_frame_renderer_default_init (LrgFrameRendererInterface *iface)
{
	(void) iface;
}

/* The base 2 or 3 digits of @i mirrored behind the point. */
static gdouble
radical_inverse (guint i,
                 guint base)
{
	gdouble r = 0.0, f = 1.0;

	while (i > 0)
	{
		f /= (gdouble) base;
		r += f * (gdouble) (i % base);
		i /= base;
	}
	return r;
}

void
lrg_frame_sample_init (LrgFrameSample *sample,
                       guint           frame,
                       guint           index,
                       guint           count,
                       gdouble         time)
{
	gdouble u, v, r, a;

	g_return_if_fail (sample != NULL);
	g_return_if_fail (count > 0 && index < count);

	memset (sample, 0, sizeof *sample);
	sample->frame = frame;
	sample->index = index;
	sample->count = count;
	sample->time = time;
	if (count == 1)
		return;

	/* Even area on the disc: the radius is the root of a uniform number */
	u = fmod (0.5 + (gdouble) index * R2_X, 1.0);
	v = fmod (0.5 + (gdouble) index * R2_Y, 1.0);
	r = sqrt (u);
	a = 2.0 * G_PI * v;
	sample->lens_x = (gfloat) (r * cos (a));
	sample->lens_y = (gfloat) (r * sin (a));

	/* Another pattern in the pixel, so the two do not line up */
	sample->pixel_x = (gfloat) (radical_inverse (index + 1, 2) - 0.5);
	sample->pixel_y = (gfloat) (radical_inverse (index + 1, 3) - 0.5);
}

gboolean
lrg_frame_renderer_begin (LrgFrameRenderer  *self,
                          gint               width,
                          gint               height,
                          GError           **error)
{
	LrgFrameRendererInterface *iface;

	g_return_val_if_fail (LRG_IS_FRAME_RENDERER (self), FALSE);
	g_return_val_if_fail (width > 0 && height > 0, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	iface = LRG_FRAME_RENDERER_GET_IFACE (self);
	return (iface->begin != NULL) ? iface->begin (self, width, height, error) : TRUE;
}

gboolean
lrg_frame_renderer_render (LrgFrameRenderer      *self,
                           LrgWorld3D            *world,
                           const LrgCameraShot   *shot,
                           const LrgFrameSample  *sample,
                           LrgHdrImage           *out,
                           GError               **error)
{
	LrgFrameRendererInterface *iface;

	g_return_val_if_fail (LRG_IS_FRAME_RENDERER (self), FALSE);
	g_return_val_if_fail (LRG_IS_WORLD3D (world), FALSE);
	g_return_val_if_fail (shot != NULL && sample != NULL, FALSE);
	g_return_val_if_fail (LRG_IS_HDR_IMAGE (out), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	iface = LRG_FRAME_RENDERER_GET_IFACE (self);
	g_return_val_if_fail (iface->render != NULL, FALSE);
	return iface->render (self, world, shot, sample, out, error);
}

void
lrg_frame_renderer_end (LrgFrameRenderer *self)
{
	LrgFrameRendererInterface *iface;

	g_return_if_fail (LRG_IS_FRAME_RENDERER (self));

	iface = LRG_FRAME_RENDERER_GET_IFACE (self);
	if (iface->end != NULL)
		iface->end (self);
}
