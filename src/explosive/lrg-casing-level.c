/* lrg-casing-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "../air/lrg-air-gun-component-private.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "lrg-casing-private.h"

#define MOST_FLY   260u       /* pieces that are followed: the others are lighter still */
#define LIGHTEST   2e-5       /* kg: less than this stops within some metres and harms nobody */
#define HEARD      14u        /* whose hits are heard */

guint
_lrg_casing_throw (LrgWorld3D      *world,
                   const LrgCasing *casing,
                   const gchar     *explosive,
                   gdouble          charge,
                   const gfloat    *at,
                   const gfloat    *turn,
                   guint            body,
                   gdouble          time,
                   guint64          seed)
{
	g_autofree LrgFragment       *pieces = g_new (LrgFragment, MOST_FLY);
	g_autoptr(LrgEntity3D)        entity = NULL;
	g_autoptr(LrgAirGunComponent) thrower = NULL;
	guint                         n, i;

	n = lrg_casing_break (casing, explosive, charge, seed, pieces, MOST_FLY, NULL);
	if (n == 0)
		return 0;
	/* what bullets do to a level is done by a gun: this one has no barrel, and goes again at once */
	entity = lrg_entity3d_new_with_name ("Fragments");
	thrower = g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, "range", 300.0, "flash", FALSE, NULL);
	_lrg_air_gun_component_set_driven (thrower, TRUE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (thrower));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < n; i++)
	{
		const LrgFragment *one = &pieces[i];
		const gfloat       way[3] = { (gfloat) one->way[0], (gfloat) one->way[1], (gfloat) one->way[2] };
		const gdouble      edge = lrg_det_cbrt (one->mass / casing->density);
		gfloat             goes[3];
		LrgLoad            load;

		if (one->mass < LIGHTEST)
			break;
		lrg_math3d_quat_rotate_vector (turn, way, goes);
		/* a chunk with edges, of steel that was torn */
		lrg_load_init_projectile (&load, LRG_LOAD_NOSE_FLAT, one->mass, 1.2 * edge, one->speed, 600e6);
		load.length = 1.2 * edge;
		load.yaw = 0.8;
		if (!_lrg_air_gun_component_fragment (thrower, &load, one->reach, at, goes, body, time, i < HEARD))
			break;
	}
	if (lrg_entity3d_get_world (entity) == world)
		(void) lrg_world3d_remove_entity (world, entity);
	return i;
}
