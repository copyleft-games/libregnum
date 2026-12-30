/* lrg-ground-draw.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../automotive/lrg-footing-private.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../automotive/lrg-track-drive-component.h"
#include "../world3d/lrg-item-shader-private.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "lrg-ground-draw-private.h"
#include "lrg-ground-spray-private.h"

/* A wheel that was farther away than this in the step before was put there. */
#define LEAPS 1.0

/* where a wheel or a track was printed last */
typedef struct
{
	gconstpointer owner;
	guint         index;
	gboolean      seen;
	gdouble       at[2];
} Foot;

struct _LrgGroundDraw
{
	LrgGroundRenderer *renderer;
	LrgGroundSpray    *spray;
	LrgLightSet       *lights;     /* that it was lit with last: where the sun is */
	GArray            *feet;       /* Foot */
	gdouble            time;       /* s, for the drops that fall into water */
};

LrgGroundDraw *
_lrg_ground_draw_new (LrgGround *ground)
{
	LrgGroundDraw *self = g_new0 (LrgGroundDraw, 1);

	self->renderer = lrg_ground_renderer_new (ground);
	self->spray = lrg_ground_spray_new (self->renderer);
	self->feet = g_array_new (FALSE, FALSE, sizeof (Foot));
	return self;
}

void
_lrg_ground_draw_free (LrgGroundDraw *self)
{
	if (self == NULL)
		return;
	lrg_ground_spray_release_gpu (self->spray);
	lrg_ground_renderer_release_gpu (self->renderer);
	g_clear_object (&self->spray);
	g_clear_object (&self->renderer);
	g_clear_object (&self->lights);
	g_array_unref (self->feet);
	g_free (self);
}

LrgGroundRenderer *
_lrg_ground_draw_get_renderer (LrgGroundDraw *self)
{
	return self->renderer;
}

LrgGroundSpray *
_lrg_ground_draw_get_spray (LrgGroundDraw *self)
{
	return self->spray;
}

/* ==========================================================================
 * What wheels and tracks do
 * ========================================================================== */

static Foot *
find_foot (LrgGroundDraw *self,
           gconstpointer  owner,
           guint          index)
{
	guint i;

	for (i = 0; i < self->feet->len; i++)
	{
		Foot *foot = &g_array_index (self->feet, Foot, i);

		if (foot->owner == owner && foot->index == index)
			return foot;
	}
	return NULL;
}

/* A guess from how far it stands out: the file of a tire does not name its pattern. */
static LrgGroundTread
find_tread (const LrgFooting *in)
{
	if (in->crawler)
		return LRG_GROUND_TREAD_BARS;
	if (in->lug < 0.002)
		return LRG_GROUND_TREAD_SMOOTH;
	if (in->lug < 0.0105)
		return LRG_GROUND_TREAD_ROAD;
	return in->lug < 0.025 ? LRG_GROUND_TREAD_BLOCKS : LRG_GROUND_TREAD_LUGS;
}

static void
follow_one (LrgGroundDraw    *self,
            gconstpointer     owner,
            guint             index,
            const LrgFooting *in,
            gboolean          prints,
            gfloat            spray)
{
	Foot *foot = find_foot (self, owner, index);

	if (in->ground != lrg_ground_renderer_get_ground (self->renderer))
		return;
	if (foot == NULL)
	{
		const Foot fresh = { owner, index, TRUE, { in->at[0], in->at[1] } };

		g_array_append_val (self->feet, fresh);
		foot = &g_array_index (self->feet, Foot, self->feet->len - 1u);
	}
	foot->seen = TRUE;
	if (prints)
	{
		if (hypot (in->at[0] - foot->at[0], in->at[1] - foot->at[1]) > LEAPS)
			memcpy (foot->at, in->at, sizeof foot->at);
		lrg_ground_renderer_add_print (self->renderer, foot->at, in->at, in->ahead, in->length, in->width, in->along,
		                               find_tread (in), CLAMP (in->lug, 0.0, 0.03));
	}
	memcpy (foot->at, in->at, sizeof foot->at);
	if (spray > 0.0f && in->thrown > 0.0)
	{
		/* it leaves where the tread leaves the ground, on the side that it goes to */
		const gdouble way = in->slides >= 0.0 ? -1.0 : 1.0;
		const gdouble fast = MIN (fabs (in->slides), 14.0);
		const gdouble back = 0.4 * in->length;
		const gdouble place[3] = { in->at[0] + way * back * in->ahead[0], in->height + 0.03, in->at[1] + way * back * in->ahead[1] };
		const gdouble velocity[3] = { (in->goes + way * 0.75 * fast) * in->ahead[0], 0.55 * fast, (in->goes + way * 0.75 * fast) * in->ahead[1] };

		lrg_ground_spray_throw (self->spray, place, velocity, in->thrown * (gdouble) spray, in->soil);
	}
}

void
_lrg_ground_draw_follow (LrgGroundDraw *self,
                         LrgWorld3D    *world,
                         gboolean       prints,
                         gfloat         spray)
{
	g_autoptr(GPtrArray) cars = NULL;
	g_autoptr(GPtrArray) crawlers = NULL;
	LrgFooting           in;
	guint                i;
	guint                axle;
	guint                side;

	if (!prints && !(spray > 0.0f))
		return;
	for (i = 0; i < self->feet->len; i++)
		g_array_index (self->feet, Foot, i).seen = FALSE;
	cars = lrg_world3d_get_components_of_type (world, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	for (i = 0; cars != NULL && i < cars->len; i++)
	{
		LrgMotorVehicle *car = lrg_motor_vehicle_component_get_vehicle (g_ptr_array_index (cars, i));
		LrgMotorWheel    wheel;

		for (axle = 0; car != NULL && lrg_motor_vehicle_get_wheel (car, axle, 0, &wheel); axle++)
			for (side = 0; side < 2u; side++)
				if (_lrg_motor_vehicle_get_footing (car, axle, side, &in))
					follow_one (self, car, 2u * axle + side, &in, prints, spray);
	}
	crawlers = lrg_world3d_get_components_of_type (world, LRG_TYPE_TRACK_DRIVE_COMPONENT);
	for (i = 0; crawlers != NULL && i < crawlers->len; i++)
	{
		LrgTrackDrive *drive = lrg_track_drive_component_get_drive (g_ptr_array_index (crawlers, i));

		for (side = 0; drive != NULL && side < 2u; side++)
			if (_lrg_track_drive_get_footing (drive, side, &in))
				follow_one (self, drive, side, &in, prints, spray);
	}
	/* in the air, on a road or gone: its next print begins anew */
	for (i = self->feet->len; i-- > 0u;)
		if (!g_array_index (self->feet, Foot, i).seen)
			g_array_remove_index_fast (self->feet, i);
}

void
_lrg_ground_draw_burst (LrgGroundDraw         *self,
                        LrgGroundEjecta       *ejecta,
                        const LrgGroundBlast  *blast,
                        const LrgGroundCrater *crater,
                        gfloat                 much)
{
	const guint n = lrg_ground_ejecta_get_n_clods (ejecta);
	guint       i;

	for (i = n - MIN (crater->clods, n); i < n; i++)
	{
		LrgGroundClod clod;

		if (lrg_ground_ejecta_get_clod (ejecta, i, &clod))
			_lrg_ground_spray_burst (self->spray, clod.at, clod.velocity, (gfloat) clod.radius, clod.soil, crater->clods, much);
	}
	_lrg_ground_spray_cloud (self->spray, blast->at, crater->masses, crater->radius, much);
}

void
_lrg_ground_draw_advance (LrgGroundDraw *self,
                          gdouble        rain,
                          gdouble        seconds)
{
	if (seconds > 0.0)
		self->time += seconds;
	lrg_ground_renderer_set_rain (self->renderer, (gfloat) rain, self->time);
	if (seconds > 0.0)
		lrg_ground_spray_step (self->spray, MIN (seconds, 0.1));
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static void
draw_ground (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	LrgGroundDraw             *self = item->user_data;
	LrgWorld3DRenderer        *renderer = pass_data;
	const LrgWorld3DRenderPass pass = _lrg_world3d_renderer_get_item_pass (renderer);

	if (pass == LRG_WORLD3D_RENDER_PASS_SHADOW)
	{
		LrgShadowRenderer *shadows = lrg_world3d_renderer_get_shadow_renderer (renderer);

		(void) lrg_ground_renderer_draw_depth (self->renderer, shadows);
		lrg_ground_spray_draw_depth (self->spray, shadows);
	}
	else if (pass == LRG_WORLD3D_RENDER_PASS_PREPASS)
	{
		(void) lrg_ground_renderer_draw_depth (self->renderer, NULL);
		lrg_ground_spray_draw_depth (self->spray, NULL);
	}
	else if (pass == LRG_WORLD3D_RENDER_PASS_OPAQUE)
	{
		LrgLightSet *lights = lrg_world3d_renderer_get_light_set (renderer);

		g_set_object (&self->lights, lights);
		if (lights != NULL)
			(void) lrg_ground_renderer_draw (self->renderer, lights);
	}
}

static void
draw_spray (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	LrgGroundDraw      *self = item->user_data;
	LrgWorld3DRenderer *renderer = pass_data;
	LrgLightSet        *lights = lrg_world3d_renderer_get_light_set (renderer);

	if (lights != NULL && _lrg_world3d_renderer_get_item_pass (renderer) == LRG_WORLD3D_RENDER_PASS_TRANSPARENT)
		lrg_ground_spray_draw (self->spray, lights);
}

void
_lrg_ground_draw_collect (LrgGroundDraw       *self,
                          LrgRenderList       *list,
                          const LrgRenderItem *base)
{
	LrgRenderItem item = *base;
	gfloat        eye[3];
	gdouble       at[3];
	guint         i;
	guint         flying;
	guint         lying;
	guint         puffs;

	lrg_render_list_get_eye (list, eye);
	for (i = 0; i < 3u; i++)
		at[i] = (gdouble) eye[i];
	(void) lrg_ground_renderer_update (self->renderer, self->lights, at);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.user_data = self;
	item.draw_func = draw_ground;
	item.flags = LRG_RENDER_ITEM_FLAG_CAST_SHADOW | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | LRG_RENDER_ITEM_FLAG_NO_CULL | LRG_RENDER_ITEM_FLAG_CHANGES;
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | G_GUINT64_CONSTANT (0x400);
	lrg_render_list_add (list, &item);
	lrg_ground_spray_count (self->spray, &flying, &lying, &puffs);
	if (flying + lying + puffs == 0u)
		return;
	item.draw_func = draw_spray;
	item.flags = LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_NO_CULL | LRG_RENDER_ITEM_FLAG_CHANGES;
	item.sort_key++;
	lrg_render_list_add (list, &item);
}
