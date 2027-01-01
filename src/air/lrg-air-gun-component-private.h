/* lrg-air-gun-component-private.h - a gun that something else works
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-gun-component.h"
#include "../firearm/lrg-trajectory.h"
#include "../replay/lrg-sim-stateful.h"
#include "../substance/lrg-failure.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-net-private.h"

G_BEGIN_DECLS

/* One round out of the muzzle. */
typedef struct
{
	LrgTrajectoryBody body;       /* of one of its bullets */
	gdouble           speed;      /* m/s */
	guint             pellets;
	gdouble           spread;     /* radians: the farthest from the middle */
	gdouble           up;         /* radians that the barrel looks above and to the left of the line */
	gdouble           left;
	gdouble           twist;      /* m for a turn */
	gdouble           quiet;      /* dB that a suppressor takes from the blast */
	gdouble           flash;      /* m, of the flame before the muzzle */
	const LrgLoad    *load;       /* what it is made of; NULL for a lump */
	gboolean          flies;      /* in time: it falls and drifts; else straight and at once */
	const AirNetShot *told;       /* on a guest: where the muzzle was on the host */
} AirGunRound;

/* A bullet on its way. */
typedef struct
{
	LrgTrajectory now;
	gfloat        was[3];         /* where it was a step ago */
	gboolean      glows;          /* its tracer burns */
} AirGunFlying;

/* It fires only when it is told to, and throws no cases out. */
G_GNUC_INTERNAL void     _lrg_air_gun_component_set_driven (LrgAirGunComponent *self,
                                                            gboolean            driven);
/* Fires @round at @time of the level; the muzzle is where its entity is.  FALSE: the level,
 * or the gun, went away over it. */
G_GNUC_INTERNAL gboolean _lrg_air_gun_component_shoot      (LrgAirGunComponent *self,
                                                            const AirGunRound  *round,
                                                            gdouble             time);
G_GNUC_INTERNAL guint    _lrg_air_gun_component_get_flying (LrgAirGunComponent *self,
                                                            guint               index,
                                                            AirGunFlying       *out);

/* The bullets in the air and the dice of the gun, for who saves it. */
G_GNUC_INTERNAL void     _lrg_air_gun_component_save_flying (LrgAirGunComponent *self,
                                                             LrgStateBuffer     *buffer);
/* Only the dice and the counts */
G_GNUC_INTERNAL void     _lrg_air_gun_component_save_dice   (LrgAirGunComponent *self,
                                                             LrgStateBuffer     *buffer);
G_GNUC_INTERNAL void     _lrg_air_gun_component_load_dice   (LrgAirGunComponent *self,
                                                             LrgStateBuffer     *buffer);
G_GNUC_INTERNAL gboolean _lrg_air_gun_component_load_flying (LrgAirGunComponent *self,
                                                             LrgStateBuffer     *buffer);

/* A piece of @load that flies from @from at once, for who has no gun: @reach m of air take it to
 * 1 / e of its speed.  FALSE: the level, or this, went away over it. */
G_GNUC_INTERNAL gboolean _lrg_air_gun_component_fragment   (LrgAirGunComponent *self,
                                                            const LrgLoad      *load,
                                                            gdouble             reach,
                                                            const gfloat       *from,
                                                            const gfloat       *way,
                                                            guint               shooter,
                                                            gdouble             time,
                                                            gboolean            heard);

/* A case that is thrown out: a body with its own look and its own way. */
typedef struct
{
	gfloat       at[3];
	gfloat       turn[4];         /* of the gun: its case looks along -Z of that */
	gfloat       velocity[3];
	gfloat       spin[3];         /* radians a second */
	gfloat       mass;
	gfloat       radius;
	gfloat       length;
	LrgEntity3D *look;            /* its head at the origin, looking along -Z */
	gfloat       smokes;          /* s that a thread of smoke comes out of it */
	gboolean     link;            /* a piece of bent sheet steel, and no case */
} AirGunCase;

G_GNUC_INTERNAL void     _lrg_air_gun_component_throw      (LrgAirGunComponent *self,
                                                            const AirGunCase   *what);

G_END_DECLS
