/* lrg-snuff-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-fire-component.h"
#include "../destruction/lrg-fire-system.h"
#include "../flame/lrg-flame-component-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../flame/lrg-open-air.h"
#include "../flame/lrg-smoke-veil.h"
#include "../flame/lrg-room-fire-private.h"
#include "../substance/lrg-substance-parts.h"
#include "lrg-blowout-component-private.h"
#include "lrg-snuff-private.h"

/* m that the wave had to go to @to, round corners; below 0 when it does not get there */
static gdouble
way_to (LrgBlastField *field,
        const gfloat  *to)
{
	g_autoptr(GPtrArray) waves = lrg_blast_field_get_waves (field, to);

	return waves->len > 0 ? ((const LrgBlastWave *) g_ptr_array_index (waves, 0))->distance : -1.0;
}

/* m from @tnt within which a cell of a fire3d goes out */
static gdouble
find_reach (gdouble       tnt,
            LrgBlastBurst burst)
{
	LrgSnuffFire fire;
	LrgSnuffing  what;
	gdouble      low = 0.0, high = 60.0 * lrg_det_cbrt (tnt);
	guint        i;

	/* what burns with many others round it is blown out as they are: two metres of fire */
	lrg_snuff_fire_init (&fire, 64.0 * BURNING_CELL_WATTS, 2.0);
	for (i = 0; i < 24u; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (lrg_snuff_blast (&fire, tnt, middle, burst, &what))
			low = middle;
		else
			high = middle;
	}
	return low;
}

guint
_lrg_snuff_level (LrgWorld3D    *world,
                  LrgEntity3D   *entity,
                  LrgBlastField *field,
                  const gfloat  *at,
                  gdouble        tnt,
                  LrgBlastBurst  burst,
                  gdouble        shows,
                  gboolean       decides)
{
	g_autoptr(GPtrArray) fires = NULL;
	LrgFireSystem       *cells;
	FlameLevel          *level;
	guint                i, n = 0;

	if (!(tnt > 0.0))
		return 0;
	if (lrg_substance_part_get_state (G_OBJECT (world), LRG_FLAME_SYSTEM_SMOKE_HIDES) == LRG_SUBSTANCE_SWITCH_ON)
		lrg_smoke_veil_push (lrg_smoke_veil_of (world), at, tnt);
	if (!decides)
		goto show;
	if (lrg_substance_part_get_state (G_OBJECT (entity), LRG_FLAME_SYSTEM_AIR_OUTDOORS) == LRG_SUBSTANCE_SWITCH_ON)
	{
		const gfloat over[3] = { at[0], at[1] + (gfloat) (0.5 * lrg_det_cbrt (tnt)), at[2] };

		/* the oxygen of 2.7 m3 of air for a kg, and 0.7 m3 of its gas when it has cooled */
		lrg_open_air_take (lrg_open_air_of (world), over, 1.75 * lrg_det_cbrt (tnt), 3.4 * tnt, 1.9 * lrg_det_pow (4.6e3 * tnt, 0.2));
	}

	/* what burns by itself asks for no switch: it is new with them */
	fires = lrg_world3d_get_components_of_type (world, LRG_TYPE_BLOWOUT_COMPONENT);
	for (i = 0; i < fires->len; i++)
	{
		LrgBlowoutComponent *well = g_ptr_array_index (fires, i);
		LrgEntity3D         *on = lrg_component_get_entity (LRG_COMPONENT (well));
		LrgSnuffFire         fire;
		LrgSnuffing          what;
		gfloat               there[3];
		gdouble              away;

		if (on == NULL || lrg_component_get_world3d (LRG_COMPONENT (well)) != world || !_lrg_blowout_component_describe (well, &fire))
			continue;
		lrg_entity3d_get_world_position (on, there);
		away = way_to (field, there);
		/* hot steel lights it again, but that takes a moment: the flames are gone first */
		if (away >= 0.0)
			(void) lrg_snuff_blast (&fire, tnt, away, burst, &what);
		if (away >= 0.0 && what.out && lrg_blowout_component_put_out (well))
			n++;
	}
	g_clear_pointer (&fires, g_ptr_array_unref);
	fires = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);
	for (i = 0; i < fires->len; i++)
	{
		LrgFlameComponent *flame = g_ptr_array_index (fires, i);
		LrgEntity3D       *on = lrg_component_get_entity (LRG_COMPONENT (flame));
		LrgSnuffFire       fire;
		LrgSnuffing        what;
		gdouble            watts, wide, away;
		gfloat             there[3];

		/* a handler of the one before may have taken this one away */
		if (on == NULL || lrg_component_get_world3d (LRG_COMPONENT (flame)) != world || !_lrg_flame_component_describe (flame, &watts, &wide))
			continue;
		lrg_entity3d_get_world_position (on, there);
		lrg_snuff_fire_init (&fire, watts, wide);
		/* most are too far off, also in the open */
		away = sqrt ((gdouble) ((there[0] - at[0]) * (there[0] - at[0]) + (there[1] - at[1]) * (there[1] - at[1]) + (there[2] - at[2]) * (there[2] - at[2])));
		if (!lrg_snuff_blast (&fire, tnt, away, burst, &what))
			continue;
		away = way_to (field, there);
		if (away >= 0.0 && lrg_snuff_blast (&fire, tnt, away, burst, &what))
		{
			n++;
			_lrg_flame_component_blow_out (flame);
		}
	}
show:
	if (!_lrg_flames_are_on (G_OBJECT (entity)))
		return n;
	cells = decides ? lrg_fire_component_find (world) : NULL;
	if (cells != NULL && lrg_fire_system_get_burning_count (cells) > 0)
	{
		const gdouble here[3] = { (gdouble) at[0], (gdouble) at[1], (gdouble) at[2] };

		n += lrg_fire_system_extinguish (cells, here, find_reach (tnt, burst), 5000.0);
	}
	level = _lrg_flame_level_of (world, TRUE);
	if (level != NULL)
		_lrg_flame_level_burst (level, at, tnt, shows);
	return n;
}
