/* lrg-casing-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-gun-component-private.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../substance/lrg-failure.h"
#include "../substance/lrg-substance-library.h"
#include "lrg-casing-private.h"

#define MOST_FLY   260u       /* pieces that are followed: the others are lighter still */
#define LIGHTEST   2e-5       /* kg: less than this stops within some metres and harms nobody */
#define JET_SPEED  2500.0     /* m/s: as fast as the law for bullets may be asked; jets go 7000 to 9000 */
#define HEARD      14u        /* whose hits are heard */

/* The least mass with which @load comes through @thick of @made.  @density is for its length. */
static gboolean
weigh (LrgLoad      *load,
       LrgSubstance *made,
       gdouble       thick,
       gdouble       density)
{
	gdouble low = 1e-5, high = 1e4;
	guint   i;

	for (i = 0; i < 40; i++)
	{
		g_autoptr(LrgFailurePanel) plate = lrg_failure_panel_new (2.0, 2.0, TRUE);
		g_autoptr(GArray)          marks = NULL;

		load->mass = sqrt (low * high);
		if (load->core_diameter > 0.0)
			load->core_mass = load->mass;
		load->length = load->mass / (density * 0.25 * LRG_DET_PI * load->diameter * load->diameter);
		load->core_length = load->core_diameter > 0.0 ? load->length : 0.0;
		(void) lrg_failure_panel_add_layer (plate, (LrgSubstanceAskFunc) lrg_substance_ask, made, thick, 0.0);
		marks = lrg_failure_panel_strike (plate, load);
		if (marks->len > 0 && g_array_index (marks, LrgFailureMark, 0).through)
			high = load->mass;
		else
			low = load->mass;
	}
	load->mass = high;
	if (load->core_diameter > 0.0)
		load->core_mass = high;
	return high < 0.99e4;
}

gboolean
lrg_casing_init_jet (LrgLoad *load,
                     gdouble  steel)
{
	LrgSubstance *armour;

	g_return_val_if_fail (load != NULL, FALSE);
	lrg_load_init_projectile (load, LRG_LOAD_NOSE_POINTED, 1.0, 0.01, JET_SPEED, 6e9);
	if (!(steel >= 0.001 && steel <= 2.0))
		return FALSE;
	armour = lrg_substance_library_get (lrg_substance_library_get_default (), "armour-steel", NULL);
	if (armour == NULL)
		return FALSE;
	/* a tenth as wide as it goes deep, 40 mm at the most: a guess */
	load->diameter = load->core_diameter = CLAMP (0.1 * steel, 0.004, 0.04);
	load->core_strength = 6e9;
	load->core_hardness = 5e10;
	return weigh (load, armour, steel, 17000.0);
}

gboolean
_lrg_casing_burn_through (LrgFailureComponent *panel,
                          const gfloat        *point,
                          const gfloat        *way,
                          gdouble              wide)
{
	g_autofree gchar *name = NULL;
	LrgFailureSheet  *sheet = lrg_failure_component_get_sheet (panel);
	LrgSubstance     *made;
	LrgLoad           load;
	LrgFailureMark    mark;
	gdouble           thick = 0.0;

	g_object_get (panel, "made-of", &name, NULL);
	made = name != NULL ? lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL) : NULL;
	if (made == NULL || sheet == NULL)
		return FALSE;
	lrg_failure_sheet_get_size (sheet, NULL, NULL, &thick);
	/* what melted falls out: a plug that is pushed through as gently as goes */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_FLAT, 1.0, wide, 250.0, 6e9);
	if (!(thick > 0.0) || !weigh (&load, made, thick, 7850.0))
		return FALSE;
	load.mass *= 1.1;
	return lrg_failure_component_strike (panel, &load, point, way, &mark) && mark.through;
}

gboolean
_lrg_casing_throw_jet (LrgWorld3D   *world,
                       gdouble       steel,
                       const gfloat *at,
                       const gfloat *turn,
                       guint         body,
                       gdouble       time)
{
	static const gfloat           ahead[3] = { 0.0f, 0.0f, -1.0f };
	g_autoptr(LrgEntity3D)        entity = NULL;
	g_autoptr(LrgAirGunComponent) thrower = NULL;
	gfloat                        goes[3];
	LrgLoad                       load;

	if (!lrg_casing_init_jet (&load, steel))
		return FALSE;
	entity = lrg_entity3d_new_with_name ("Jet");
	thrower = g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, "range", 60.0, "flash", FALSE, NULL);
	_lrg_air_gun_component_set_driven (thrower, TRUE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (thrower));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (world, entity);
	lrg_math3d_quat_rotate_vector (turn, ahead, goes);
	/* it tears apart in the air: after some metres little is left (a guess) */
	(void) _lrg_air_gun_component_fragment (thrower, &load, 8.0, at, goes, body, time, TRUE);
	if (lrg_entity3d_get_world (entity) == world)
		(void) lrg_world3d_remove_entity (world, entity);
	return TRUE;
}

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
