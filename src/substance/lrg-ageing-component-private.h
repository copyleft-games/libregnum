/* lrg-ageing-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What an ageing3d has, and what it does with the things around it (lrg-ageing-level.c).
 */

#pragma once

#include "lrg-ageing-component.h"
#include "lrg-melt-pool.h"
#include "lrg-substance.h"
#include "../air/lrg-air-gas.h"
#include "../graphics/lrg-material.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

struct _LrgAgeingComponent
{
	LrgComponent       parent_instance;

	LrgAgeingSettings *settings;     /* of its entity */

	gchar       *material;
	gboolean     material_given;   /* somebody said it; else it is what its entity is made of */
	gboolean     thickness_given;
	LrgSubstance *stuff;           /* what came of that, while there is any of the two below */
	gchar       *climate;
	gchar       *coat;
	gdouble      thickness;
	gdouble      coat_thickness;
	gdouble      area;
	gdouble      years;            /* at the start */
	gdouble      pace;             /* years by second */
	gdouble      fall;
	guint        faces;
	gboolean     tints;

	gdouble      time;             /* years now; NaN until it starts */
	LrgAgeing   *ageing;
	LrgHeating  *heating;
	LrgMaterial *before;           /* what was drawn with before it was tinted */
	LrgMaterial *tinted;
	gchar       *save_id;

	/* of the level around it */
	GWeakRef     air;
	guint        air_wait;
	GWeakRef     liquid;           /* LrgLiquidParticlesComponent */
	guint        liquid_wait;
	guint        melt;             /* the number its melt has there, by one more; 0: none */
	guint        slag;
	gpointer     liquid_known;     /* the particles that is for; not looked into */
	guint        drip;
	guint        round;            /* of the neighbours */
	gboolean     listed;
	LrgWorld3D  *member_of;        /* weak */
	gboolean     in_fire[2];
	LrgHeatFace  calm[2];          /* what is at its faces when there is no fire */
	gfloat       liquid_at[3], liquid_size[3];
	gdouble      weighed[2];
	LrgMeltPool *pool;
	gchar       *pool_waits;       /* what was saved of it, until there is a world */
	LrgEntity3D *pool_seen;
	gfloat       pool_at[3];
	gdouble      cold_moment;      /* Nm/m it bore when it was made; NaN: not asked yet */
	gdouble      cold_bow;
	gdouble      bears;            /* by that, as hot as it was when it was last asked */
	gdouble      stiff;
	gdouble      fire_took;        /* m that the thing that ages was told are burnt */
	gdouble      asked_at;         /* its warmth then */
	gdouble      asked_sound;
	gdouble      told[2];          /* warmth and char that its condition was told */
};

/* m2 of its largest side, or what it was told */
G_GNUC_INTERNAL
gdouble _lrg_ageing_level_get_area   (LrgAgeingComponent *self);
/* before it is heated for @dt: the fire of the level, and its neighbours */
G_GNUC_INTERNAL
void    _lrg_ageing_level_before     (LrgAgeingComponent *self,
                                      LrgWorld3D         *world,
                                      gdouble             dt);
/* and after: where its melt goes, and what its condition3d is told */
G_GNUC_INTERNAL
void    _lrg_ageing_level_after      (LrgAgeingComponent *self,
                                      LrgWorld3D         *world,
                                      LrgAirGas          *gas,
                                      guint               room,
                                      gdouble             dt);
/* lrg_ageing_look(), with a condition3d beside it when that is wanted */
G_GNUC_INTERNAL
void    _lrg_ageing_level_look       (LrgAgeingComponent *self,
                                      gdouble             time);
/* a weight3d beside it learns what is gone */
G_GNUC_INTERNAL
void    _lrg_ageing_level_weigh      (LrgAgeingComponent *self);
G_GNUC_INTERNAL
void    _lrg_ageing_level_leave      (LrgAgeingComponent *self);
G_GNUC_INTERNAL
void    _lrg_ageing_level_load_pool  (LrgAgeingComponent *self,
                                      const gchar        *text);

/* What years and heat have left of the stiffness of @entity against bending and of the
 * moment it bears, 1 for all of it.  %FALSE when it has no ageing3d, or none for which that
 * is switched on ("weakens", "heat-weakens"). */
G_GNUC_INTERNAL
gboolean _lrg_ageing_level_get_left  (LrgEntity3D *entity,
                                      gdouble     *out_stiffness,
                                      gdouble     *out_moment);

G_END_DECLS
