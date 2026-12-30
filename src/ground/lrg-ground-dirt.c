/* lrg-ground-dirt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lrg-ground-dirt-private.h.  A wheel saves up what it throws at its car and lets it go
 * in splashes, each at one place over or behind it.  How it looks, dries and is washed off
 * is up to the condition of the car.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ground-dirt-private.h"

#include "../automotive/lrg-footing-private.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../automotive/lrg-track-drive-component.h"
#include "../core/lrg-math3d.h"
#include "../substance/lrg-condition-component.h"
#include "../substance/lrg-surface-drops-private.h"

/* Guesses, all of them */
#define HITS     0.045          /* of what a spinning wheel throws, that lands on what it carries */
#define CARRIES  0.012          /* of the soil between its lugs, that comes off on it as it rolls */
#define FILLS    0.3            /* of a tread is gaps */
#define SPLASH   0.004          /* kg of one splash */
#define SPREADS  0.05           /* m, radius of the smallest */
#define MOST     8u             /* splashes of a wheel in a step */
#define UNSHAPED 0.3            /* of what is thrown that sticks to a car whose shape is not known */
#define TRACK    0.45           /* m, half as high as a track */
#define SLOW     1.5            /* m/s: below it nothing comes off as it rolls */

typedef struct
{
	gconstpointer owner;
	guint         index;
	gboolean      seen;
	gdouble       owed;             /* kg */
	guint32       chance;
} Foot;

struct _LrgGroundDirt
{
	GArray *feet;
};

LrgGroundDirt *
_lrg_ground_dirt_new (void)
{
	LrgGroundDirt *self = g_new0 (LrgGroundDirt, 1);

	self->feet = g_array_new (FALSE, FALSE, sizeof (Foot));
	return self;
}

void
_lrg_ground_dirt_free (LrgGroundDirt *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->feet);
	g_free (self);
}

/* What a soil leaves behind, and how well it sticks; NULL for what falls off or melts. */
static const gchar *
name_layer (guint    soil,
            gdouble *sticks)
{
	switch (soil)
	{
		case LRG_GROUND_SOIL_MUD:
			*sticks = 1.0;
			return "mud";
		case LRG_GROUND_SOIL_CLAY:
			*sticks = 0.4;
			return "mud";
		case LRG_GROUND_SOIL_LOAM:
			*sticks = 0.25;
			return "mud";
		case LRG_GROUND_SOIL_SAND:
		case LRG_GROUND_SOIL_GRAVEL:
			*sticks = 0.02;
			return "dust";
		default:
			return NULL;
	}
}

static gdouble
draw_chance (Foot *foot)
{
	foot->chance = foot->chance * 1664525u + 1013904223u;
	return (gdouble) (foot->chance >> 8) / 16777216.0;
}

/* How much of a splash meets a skin: 1 on it, 0 where it does not reach it.  The condition
 * itself would put it on the nearest spot, however far that is. */
static gdouble
find_part (LrgConditionComponent *skin,
           const gfloat          *at,
           gdouble                size,
           guint                  n_skins)
{
	LrgConditionSurface *surface = NULL;
	gfloat               world[16];
	gfloat               back[16];
	gfloat               local[3];
	gfloat               spot[3];
	gdouble              far = 0.0;
	guint                k;

	(void) _lrg_condition_component_get_place (skin, &surface);
	/* without a shape it is dirty all over or not at all: about as much as lands on one with */
	if (surface == NULL)
		return UNSHAPED / n_skins;
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (skin)), world);
	if (!lrg_math3d_invert (world, back))
		return 0.0;
	lrg_math3d_transform_point (back, at, local);
	if (!lrg_condition_surface_get_cell (surface, lrg_condition_surface_find_cell (surface, local), spot, NULL))
		return 0.0;
	lrg_math3d_transform_point (world, spot, local);
	for (k = 0; k < 3u; k++)
		far += ((gdouble) local[k] - (gdouble) at[k]) * ((gdouble) local[k] - (gdouble) at[k]);
	far = 1.0 - far / (size * size);
	return far > 0.0 ? far * far : 0.0;
}

static void
follow_foot (LrgGroundDirt    *self,
             GPtrArray        *skins,
             gconstpointer     owner,
             guint             index,
             const LrgFooting *in,
             gdouble           radius,
             gdouble           seconds)
{
	const gdouble right[2] = { -in->ahead[1], in->ahead[0] };
	const gdouble outside = (index & 1u) != 0 ? 1.0 : -1.0;
	const gdouble back = in->slides + in->goes >= 0.0 ? -1.0 : 1.0;
	const gchar  *layer;
	gdouble       sticks = 0.0;
	Foot         *foot = NULL;
	guint         i;
	guint         k;

	for (i = 0; i < self->feet->len && foot == NULL; i++)
		if (g_array_index (self->feet, Foot, i).owner == owner && g_array_index (self->feet, Foot, i).index == index)
			foot = &g_array_index (self->feet, Foot, i);
	if (foot == NULL)
	{
		const Foot fresh = { owner, index, TRUE, 0.0, 0x51ed270bu * (index + 1u) };

		g_array_append_val (self->feet, fresh);
		foot = &g_array_index (self->feet, Foot, self->feet->len - 1u);
	}
	foot->seen = TRUE;
	layer = name_layer (in->soil, &sticks);
	if (layer == NULL)
		return;
	foot->owed += sticks * HITS * MAX (in->thrown, 0.0);
	if (fabs (in->goes) > SLOW)
		foot->owed += sticks * CARRIES * FILLS * in->lug * in->width * 1500.0 * fabs (in->goes) * seconds;
	foot->owed = MIN (foot->owed, 1.5 * MOST * SPLASH);
	for (k = 0; k < MOST && foot->owed >= SPLASH; k++)
	{
		/* off the tread between straight back and up over the wheel, most of it low */
		const gdouble chance = draw_chance (foot);
		const gdouble angle = 0.25 + 1.5 * chance;
		const gdouble far = radius + 0.10 + 0.45 * draw_chance (foot) * (1.0 - 0.6 * chance);
		const gdouble beside = outside * (0.5 * in->width + 0.15) * (2.0 * draw_chance (foot) - 0.6);
		const gdouble along = back * far * cos (angle);
		gdouble       size;
		gfloat        at[3];

		at[0] = (gfloat) (in->at[0] + along * in->ahead[0] + beside * right[0]);
		at[1] = (gfloat) (in->height + radius + far * sin (angle));
		at[2] = (gfloat) (in->at[1] + along * in->ahead[1] + beside * right[1]);
		foot->owed -= SPLASH;
		/* most are small */
		size = draw_chance (foot);
		size = SPREADS * (1.0 + 4.0 * size * size);
		for (i = 0; i < skins->len; i++)
		{
			const gdouble part = find_part (g_ptr_array_index (skins, i), at, size, skins->len);

			if (part > 0.01)
				(void) _lrg_condition_component_splash (g_ptr_array_index (skins, i), layer, at, size, part * SPLASH, layer[0] == 'm' ? 1.0 : 0.0);
		}
	}
}

/* Those that remember, at an entity or below it */
static GPtrArray *
find_skins (GPtrArray   *all,
            LrgEntity3D *root)
{
	GPtrArray *mine = NULL;
	guint      i;

	for (i = 0; root != NULL && i < all->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));

		for (; entity != NULL && entity != root; entity = lrg_entity3d_get_parent (entity))
			;
		if (entity == NULL || lrg_condition_component_get_condition (g_ptr_array_index (all, i)) == NULL)
			continue;
		if (mine == NULL)
			mine = g_ptr_array_new ();
		g_ptr_array_add (mine, g_ptr_array_index (all, i));
	}
	return mine;
}

void
_lrg_ground_dirt_follow (LrgGroundDirt *self,
                         LrgWorld3D    *world,
                         LrgGround     *ground,
                         gdouble        seconds)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONDITION_COMPONENT);
	g_autoptr(GPtrArray) cars = NULL;
	g_autoptr(GPtrArray) crawlers = NULL;
	LrgFooting           in;
	LrgMotorWheel        wheel;
	guint                i;
	guint                axle;
	guint                side;

	if (all == NULL || all->len == 0)
		return;
	for (i = 0; i < self->feet->len; i++)
		g_array_index (self->feet, Foot, i).seen = FALSE;
	cars = lrg_world3d_get_components_of_type (world, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	for (i = 0; cars != NULL && i < cars->len; i++)
	{
		LrgMotorVehicle      *car = lrg_motor_vehicle_component_get_vehicle (g_ptr_array_index (cars, i));
		g_autoptr(GPtrArray)  skins = car != NULL ? find_skins (all, lrg_component_get_entity (g_ptr_array_index (cars, i))) : NULL;

		for (axle = 0; skins != NULL && lrg_motor_vehicle_get_wheel (car, axle, 0, &wheel); axle++)
			for (side = 0; side < 2u; side++)
				if (_lrg_motor_vehicle_get_footing (car, axle, side, &in) && in.ground == ground)
					follow_foot (self, skins, car, 2u * axle + side, &in, in.radius, seconds);
	}
	crawlers = lrg_world3d_get_components_of_type (world, LRG_TYPE_TRACK_DRIVE_COMPONENT);
	for (i = 0; crawlers != NULL && i < crawlers->len; i++)
	{
		LrgTrackDrive        *drive = lrg_track_drive_component_get_drive (g_ptr_array_index (crawlers, i));
		g_autoptr(GPtrArray)  skins = drive != NULL ? find_skins (all, lrg_component_get_entity (g_ptr_array_index (crawlers, i))) : NULL;

		for (side = 0; skins != NULL && side < 2u; side++)
			if (_lrg_track_drive_get_footing (drive, side, &in) && in.ground == ground)
				follow_foot (self, skins, drive, side, &in, TRACK, seconds);
	}
	for (i = self->feet->len; i-- > 0u;)
		if (!g_array_index (self->feet, Foot, i).seen)
			g_array_remove_index_fast (self->feet, i);
}
