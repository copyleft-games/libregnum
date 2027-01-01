/* lrg-scene-copy.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <rlgl.h>

#include "lrg-scene-copy-private.h"
#include "lrg-depth-prepass-private.h"

#define GL_COLOR_BIT         (0x4000)
#define GL_FRAMEBUFFER_BIND  (0x8D40)
#define GL_TEXTURE_2D_ENUM   (0x0DE1)

typedef void (*CopyTexSubImage2DFn) (guint target, gint level, gint xoffset, gint yoffset, gint x, gint y, gint w, gint h);
typedef guint (*GetErrorFn) (void);

void
_lrg_scene_copy_free (SceneCopy *self)
{
	/* takes the depth along */
	if (self->fbo != 0)
		rlUnloadFramebuffer (self->fbo);
	if (self->color != 0)
		rlUnloadTexture (self->color);
	self->fbo = self->color = self->depth = 0;
	self->w = self->h = 0;
}

static gboolean
make (SceneCopy *self,
      gint       w,
      gint       h,
      guint      depth_format)
{
	const guint active = rlGetActiveFramebuffer ();

	if (self->fbo != 0 && self->w == w && self->h == h && self->depth_format == depth_format)
		return TRUE;
	_lrg_scene_copy_free (self);
	self->fbo = rlLoadFramebuffer ();
	self->color = rlLoadTexture (NULL, w, h, self->only_depth ? RL_PIXELFORMAT_UNCOMPRESSED_GRAYSCALE : RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1);
	if (self->fbo == 0 || self->color == 0)
	{
		_lrg_scene_copy_free (self);
		rlBindFramebuffer (GL_FRAMEBUFFER_BIND, active);
		return FALSE;
	}
	rlTextureParameters (self->color, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (self->color, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (self->color, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
	rlTextureParameters (self->color, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
	rlFramebufferAttach (self->fbo, self->color, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
	self->depth = _lrg_depth_texture_new (depth_format, w, h);
	rlFramebufferAttach (self->fbo, self->depth, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
	self->depth_format = depth_format;
	rlBindFramebuffer (GL_FRAMEBUFFER_BIND, active);
	self->w = w;
	self->h = h;
	return TRUE;
}

/* OpenGL ES can only blit depth, into the same format; a desktop driver may
 * convert what cannot be blitted.  Where both fail nothing is in front of what
 * asks. */
gboolean
_lrg_scene_copy_take (SceneCopy *self,
                      guint      source,
                      gint       w,
                      gint       h)
{
	CopyTexSubImage2DFn copy = (CopyTexSubImage2DFn) rlGetProcAddress ("glCopyTexSubImage2D");
	GetErrorFn          get_error = (GetErrorFn) rlGetProcAddress ("glGetError");
	const guint         format = _lrg_depth_format_of (source);
	gboolean            done;
	guint               i;

	rlBindFramebuffer (GL_FRAMEBUFFER_BIND, source);
	if (!make (self, w, h, format))
		return FALSE;
	rlEnableFramebuffer (self->fbo);
	rlEnableDepthMask ();
	rlClearScreenBuffers ();
	rlBindFramebuffer (RL_READ_FRAMEBUFFER, source);
	rlBindFramebuffer (RL_DRAW_FRAMEBUFFER, self->fbo);
	if (!self->only_depth)
		rlBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BIT);
	done = self->depth_format != 0 && _lrg_depth_blit (source, self->fbo, w, h);
	if (!done && copy != NULL && get_error != NULL)
	{
		/* errors of earlier calls are not this one's */
		for (i = 0; i < 16 && get_error () != 0; i++)
			;
		rlBindFramebuffer (RL_READ_FRAMEBUFFER, source);
		rlActiveTextureSlot (0);
		rlEnableTexture (self->depth);
		copy (GL_TEXTURE_2D_ENUM, 0, 0, 0, 0, 0, w, h);
		rlDisableTexture ();
		done = get_error () == 0;
	}
	if (!done && !self->told)
	{
		self->told = TRUE;
		g_message ("SceneCopy: this driver does not copy the depth of the picture (format 0x%x)", self->depth_format);
	}
	return TRUE;
}
