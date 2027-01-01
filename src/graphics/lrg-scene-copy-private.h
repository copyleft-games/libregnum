/* lrg-scene-copy-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The picture so far, for what bends the light of what is behind it.  Not
 * installed.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct
{
	guint    fbo;
	guint    color;          /* half floats, bilinear */
	guint    depth;          /* in the format of the picture */
	guint    depth_format;   /* 0: the driver's choice */
	gint     w;
	gint     h;
	gboolean told;           /* logged that there is no depth */
	gboolean only_depth;     /* set by who needs no colour: @color is there and has nothing in it */
} SceneCopy;

/* Copies colour and depth of the framebuffer @source, and leaves another one
 * bound: bind yours afterwards.  FALSE when there is no memory for it. */
gboolean _lrg_scene_copy_take (SceneCopy *self,
                               guint      source,
                               gint       w,
                               gint       h);

void     _lrg_scene_copy_free (SceneCopy *self);

G_END_DECLS
