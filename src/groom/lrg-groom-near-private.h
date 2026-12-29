/* lrg-groom-near-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What of a level is near hair that swings: bodies, soft things, cloth, ropes, people and
 * their hair.  Not installed.
 */

#pragma once

#include "lrg-groom-motion.h"
#include "lrg-groom-solve-private.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* A shape at @now that was at @before (nullable: it does not move) @dt ago. */
void _lrg_groom_near_shape (GroomSpots      *spots,
                            LrgPhysicsShape *shape,
                            const gfloat    *now,
                            const gfloat    *before,
                            gfloat           dt,
                            gfloat           grip);

/* A net of triangles with its corners in the world.  @first and @around (of @n + 1 and all):
 * the triangles round each corner.  @leave: (nullable): corners that do not count. */
typedef struct
{
	const gfloat  *points;       /* 3 */
	const gfloat  *normals;      /* 3 */
	const gfloat  *velocities;   /* 3, nullable */
	const guint32 *triangles;    /* 3 */
	const guint32 *first;
	const guint32 *around;
	const guint8  *leave;
	const guint8  *rims;         /* by corner: at the edge of a sheet, nullable */
	const gfloat  *round;        /* by corner: m, how round it is there, 0: flat; nullable */
	guint          n;
	guint          n_triangles;
	gfloat         thick;        /* m that it is thicker than it is drawn */
	gfloat         grip;
} GroomNet;

/* @marks: 12 bytes for each spot that are kept from step to step, 0 at first: hair stays on the
 * side of a thing on which it was.  A sheet of cloth has two sides and needs none: hair belongs
 * on that of its root, and each time it goes through it is on the other one. */
void _lrg_groom_near_net   (GroomSpots     *spots,
                            const GroomNet *net,
                            gpointer        marks,
                            gfloat          dt);

/* A line of points that is round, such as a rope. */
void _lrg_groom_near_line  (GroomSpots     *spots,
                            const gfloat   *points,
                            const gfloat   *velocities,
                            guint           n,
                            gfloat          radius,
                            gfloat          grip);

/* Everything that is in the level but the bodies of @entity, whose hair it is.  People say
 * themselves where their skin is, see _lrg_groom_near_set_people (). */
void _lrg_groom_near_world (GroomSpots       *spots,
                            LrgWorld3D       *world,
                            LrgGroomMotion   *motion,
                            LrgEntity3D      *entity,
                            gfloat            dt);

/* Whether a body comes near the box that is faster than somebody who breathes. */
gboolean _lrg_groom_near_comes (LrgWorld3D   *world,
                                LrgEntity3D  *entity,
                                const gfloat *low,
                                const gfloat *high);

/* This hair is there for that of others, as long as it lives or until it is told %NULL. */
void _lrg_groom_near_enter (LrgGroomMotion   *motion,
                            LrgWorld3D       *world);

/* the module "person" says where people are: their skin, and which bodies are theirs */
typedef struct
{
	void     (*find) (GroomSpots  *spots,
	                  LrgGroomMotion *motion,
	                  LrgWorld3D  *world,
	                  LrgEntity3D *entity,
	                  gfloat       dt);
	/* a body of somebody whose skin counts instead */
	gboolean (*owns) (LrgWorld3D  *world,
	                  guint        body);
	gboolean (*is)   (LrgEntity3D *entity);
} GroomPeople;
void _lrg_groom_near_set_people (const GroomPeople *people);

/* Work for the thread that works out @motion: @run gets the places again, with a copy of
 * whatever it needs, for by then the level goes on.  @data is freed on the thread of the level. */
typedef void (*GroomLaterFunc) (GroomSpots *spots,
                                gpointer    data,
                                gfloat      dt);
void _lrg_groom_motion_later (LrgGroomMotion *motion,
                              GroomLaterFunc  run,
                              gpointer        data,
                              GDestroyNotify  free_data);

/* What a motion keeps for one thing from step to step, @n bytes that begin as 0; gone when
 * it is not asked for in a step. */
gpointer _lrg_groom_motion_get_marks (LrgGroomMotion *motion,
                                      gpointer        thing,
                                      guint           n);

G_END_DECLS
