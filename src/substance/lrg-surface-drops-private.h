/* lrg-surface-drops-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What draws LrgSurfaceDrops needs to know of them.  Not installed.
 */

#pragma once

#include "lrg-surface-drops.h"
#include "lrg-surface-drops-renderer.h"
#include "lrg-condition-component.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

/* A corner of the film: 12 floats. */
typedef struct
{
	gfloat position[3];
	gfloat thick;                /* m */
	gfloat normal[3];
	gfloat fog;                  /* 0 clear .. 1 fine dew */
	gfloat stain;                /* kg/m2, in it and dry below it */
	gfloat soaked;               /* 0 dry .. 1 full */
	gfloat cover;                /* share of it that is under drops */
	gfloat bead;                 /* m, their mean radius */
} FilmVertex;

/* The triangles that have film or have drunk, as a list of corners.  @out grows. */
G_GNUC_INTERNAL guint _lrg_surface_drops_collect_film (LrgSurfaceDrops *self,
                                                       GArray          *out);

/* Whether somebody else draws what is in the material: the condition3d beside it, where it is
 * shown (LrgConditionComponent:shows); films and beads stay the drops'. */
G_GNUC_INTERNAL void  _lrg_surface_drops_set_soaked_shown (LrgSurfaceDrops *self,
                                                           gboolean         shown);

/* What remembers the thing a condition3d is on, NULL while nobody does; for the drops
 * beside it. */
G_GNUC_INTERNAL LrgConditionStore *_lrg_condition_component_get_place (LrgConditionComponent  *self,
                                                                       LrgConditionSurface   **out_surface);
/* lrg_condition_component_happen() with a layer that is @wet: 0 dry .. 1 fresh */
G_GNUC_INTERNAL gdouble            _lrg_condition_component_splash (LrgConditionComponent *self,
                                                                    const gchar           *name,
                                                                    const gfloat          *position,
                                                                    gdouble                radius,
                                                                    gdouble                amount,
                                                                    gdouble                wet);

/* kg that lie on a thing and in it by its surface-drops3d and are not in its condition,
 * 0 without one; and m2 of its surface. */
G_GNUC_INTERNAL gdouble _lrg_surface_drops_component_get_load (LrgEntity3D *entity,
                                                               gdouble     *out_area);
G_GNUC_INTERNAL gdouble _lrg_surface_drops_get_mass           (LrgSurfaceDrops *self);

/* Counts up whenever something may have changed. */
G_GNUC_INTERNAL guint _lrg_surface_drops_get_serial   (LrgSurfaceDrops *self);

/* lrg_surface_drops_get_drops() for who does not ask how fast they are. */
G_GNUC_INTERNAL const LrgSurfaceDrop *_lrg_surface_drops_get_shapes (LrgSurfaceDrops *self, guint *out_n);

/* A box around all that is there, in the world; FALSE when that is nothing. */
G_GNUC_INTERNAL gboolean _lrg_surface_drops_get_bounds (LrgSurfaceDrops *self,
                                                        gfloat          *min,
                                                        gfloat          *max);

/* A box around the whole thing, drops or not. */
G_GNUC_INTERNAL void     _lrg_surface_drops_get_extent (LrgSurfaceDrops *self,
                                                        gfloat          *min,
                                                        gfloat          *max);

/* Where some eight of its points are, spread over it; how many. */
G_GNUC_INTERNAL guint    _lrg_surface_drops_get_places (LrgSurfaceDrops *self,
                                                        gfloat         (*out)[3]);

/* The depth of what the renderer drew last, for what works by depth after. */
G_GNUC_INTERNAL void     _lrg_surface_drops_renderer_draw_depth (LrgSurfaceDropsRenderer *self,
                                                                 LrgSurfaceDrops         *drops,
                                                                 LrgLightSet             *lights);

/* A constant of a law, with what it is when nobody says anything. */
typedef struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	gdouble      least;
	gdouble      most;
	const gchar *meaning;
} SurfaceDropsLaw;

/* The points that keep the film, as they are kept: good while it lives.  Who takes
 * from them books it. */
typedef struct
{
	guint         n;
	const gfloat *rest;       /* 3 a point */
	const gfloat *area;       /* m2 */
	gdouble      *film;       /* m3 */
	gdouble      *stain;      /* kg */
	gfloat       *soaked;     /* kg/m2 */
	gdouble      *crust;      /* kg */
	gdouble       capacity;
	gdouble       uptake;
	gdouble       density;
	gdouble       solids;
	guint32       pose;       /* another number when they have moved */
} SurfacePoints;

typedef void (*SurfaceDropsFollowFunc) (LrgSurfaceDrops *drops, gdouble dt, gpointer data);

G_GNUC_INTERNAL const SurfaceDropsLaw *_lrg_surface_drops_list_laws (guint *out_n);
G_GNUC_INTERNAL void          _lrg_surface_drops_get_points (LrgSurfaceDrops *self, SurfacePoints *out);
G_GNUC_INTERNAL const gfloat *_lrg_surface_drops_get_place (LrgSurfaceDrops *self, guint i);
G_GNUC_INTERNAL const gfloat *_lrg_surface_drops_get_normal (LrgSurfaceDrops *self, guint i);
G_GNUC_INTERNAL void          _lrg_surface_drops_wet_point (LrgSurfaceDrops *self, guint i, gdouble volume, gdouble stain);
G_GNUC_INTERNAL void          _lrg_surface_drops_leave (LrgSurfaceDrops *self, guint i, gdouble stain, gdouble volume);
G_GNUC_INTERNAL void          _lrg_surface_drops_book (LrgSurfaceDrops *self, gdouble added, gdouble drunk, gdouble left,
                                                       gdouble stain_added, gdouble stain_left);
G_GNUC_INTERNAL void          _lrg_surface_drops_flatten (LrgSurfaceDrops *self, const guint8 *which);
G_GNUC_INTERNAL void          _lrg_surface_drops_press (LrgSurfaceDrops *self, const guint8 *which);
/* what goes on with every advance, one of each function; without @data it ends */
G_GNUC_INTERNAL void          _lrg_surface_drops_set_follow (LrgSurfaceDrops *self, SurfaceDropsFollowFunc func, gpointer data, GDestroyNotify destroy);
G_GNUC_INTERNAL gpointer      _lrg_surface_drops_get_follow (LrgSurfaceDrops *self, SurfaceDropsFollowFunc func);

G_END_DECLS
