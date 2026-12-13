/* lrg-voxel-frame-animation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Flipbook playback over a model's frames with per-frame mesh caching.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>

#include "lrg-voxel-frame-animation.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

struct _LrgVoxelFrameAnimation
{
	GObject        parent_instance;

	LrgVoxelModel *model;
	gfloat         fps;
	gboolean       loop;
	gboolean       playing;
	gdouble        time;
	guint          frame;
	GPtrArray     *opaque;       /* LrgVoxelMeshData or NULL, per frame */
	GPtrArray     *transparent;
};

G_DEFINE_FINAL_TYPE (LrgVoxelFrameAnimation, lrg_voxel_frame_animation, G_TYPE_OBJECT)

static void
clear_object_slot (gpointer data)
{
	if (data != NULL)
		g_object_unref (data);
}

static void
lrg_voxel_frame_animation_finalize (GObject *object)
{
	LrgVoxelFrameAnimation *self = LRG_VOXEL_FRAME_ANIMATION (object);

	g_clear_object (&self->model);
	g_ptr_array_unref (self->opaque);
	g_ptr_array_unref (self->transparent);

	G_OBJECT_CLASS (lrg_voxel_frame_animation_parent_class)->finalize (object);
}

static void
lrg_voxel_frame_animation_class_init (LrgVoxelFrameAnimationClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_frame_animation_finalize;
}

static void
lrg_voxel_frame_animation_init (LrgVoxelFrameAnimation *self)
{
	self->fps = 8.0f;
	self->loop = TRUE;
	self->playing = TRUE;
	self->opaque = g_ptr_array_new_with_free_func (clear_object_slot);
	self->transparent = g_ptr_array_new_with_free_func (clear_object_slot);
}

LrgVoxelFrameAnimation *
lrg_voxel_frame_animation_new (LrgVoxelModel *model)
{
	LrgVoxelFrameAnimation *self;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (model), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_FRAME_ANIMATION, NULL);
	self->model = g_object_ref (model);
	return self;
}

LrgVoxelModel *
lrg_voxel_frame_animation_get_model (LrgVoxelFrameAnimation *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), NULL);
	return self->model;
}

void
lrg_voxel_frame_animation_set_fps (LrgVoxelFrameAnimation *self,
                                   gfloat                  fps)
{
	g_return_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self));
	g_return_if_fail (fps > 0.0f && isfinite (fps));
	/* keep the current frame: rescale the time to the new rate */
	self->time = (gdouble) self->frame / fps;
	self->fps = fps;
}

gfloat
lrg_voxel_frame_animation_get_fps (LrgVoxelFrameAnimation *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), 0.0f);
	return self->fps;
}

void
lrg_voxel_frame_animation_set_loop (LrgVoxelFrameAnimation *self,
                                    gboolean                loop)
{
	g_return_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self));
	self->loop = loop;
}

void
lrg_voxel_frame_animation_set_playing (LrgVoxelFrameAnimation *self,
                                       gboolean                playing)
{
	g_return_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self));
	self->playing = playing;
}

gboolean
lrg_voxel_frame_animation_is_playing (LrgVoxelFrameAnimation *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), FALSE);
	return self->playing;
}

gboolean
lrg_voxel_frame_animation_update (LrgVoxelFrameAnimation *self,
                                  gfloat                  delta)
{
	guint  n;
	guint  old;
	gdouble f;

	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), FALSE);

	n = MAX (lrg_voxel_model_get_frame_count (self->model), 1u);
	if (!self->playing || !(delta > 0.0f))
		return FALSE;
	old = self->frame;
	self->time += delta;
	f = floor (self->time * self->fps);
	if (f >= n)
	{
		if (self->loop)
		{
			/* wrap the time too, so it never grows without bound */
			self->time = fmod (self->time, (gdouble) n / self->fps);
			f = floor (self->time * self->fps);
			if (f >= n)
				f = n - 1;
		}
		else
		{
			f = n - 1;
			self->playing = FALSE;
		}
	}
	self->frame = (guint) f;
	return self->frame != old;
}

guint
lrg_voxel_frame_animation_get_frame (LrgVoxelFrameAnimation *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), 0);
	return self->frame;
}

void
lrg_voxel_frame_animation_set_frame (LrgVoxelFrameAnimation *self,
                                     guint                   frame)
{
	guint n;

	g_return_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self));

	n = MAX (lrg_voxel_model_get_frame_count (self->model), 1u);
	self->frame = frame % n;
	self->time = (gdouble) self->frame / self->fps;
}

LrgVoxelMeshData *
lrg_voxel_frame_animation_get_mesh (LrgVoxelFrameAnimation  *self,
                                    guint                    frame,
                                    LrgVoxelMeshData       **out_transparent)
{
	guint n;

	g_return_val_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self), NULL);

	n = MAX (lrg_voxel_model_get_frame_count (self->model), 1u);
	frame %= n;
	if (self->opaque->len < n)
	{
		g_ptr_array_set_size (self->opaque, n);
		g_ptr_array_set_size (self->transparent, n);
	}
	if (g_ptr_array_index (self->opaque, frame) == NULL)
	{
		LrgVoxelMeshData *o = lrg_voxel_mesh_data_new ();
		LrgVoxelMeshData *t = lrg_voxel_mesh_data_new ();

		lrg_voxel_model_mesh (self->model, frame, NULL, o, t);
		g_ptr_array_index (self->opaque, frame) = o;
		g_ptr_array_index (self->transparent, frame) = t;
	}
	if (out_transparent != NULL)
		*out_transparent = g_ptr_array_index (self->transparent, frame);
	return g_ptr_array_index (self->opaque, frame);
}

void
lrg_voxel_frame_animation_invalidate (LrgVoxelFrameAnimation *self)
{
	g_return_if_fail (LRG_IS_VOXEL_FRAME_ANIMATION (self));
	g_ptr_array_set_size (self->opaque, 0);
	g_ptr_array_set_size (self->transparent, 0);
}
