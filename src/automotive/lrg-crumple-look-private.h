/* lrg-crumple-look-private.h - the body of a car follows its frame, to look at
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-crumple.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

typedef struct _LrgCrumpleLook LrgCrumpleLook;

/* Whether an entity of the car stays as it is, with all below it: wheels, people */
typedef gboolean (*LrgCrumpleLookSkip) (LrgEntity3D *entity,
                                        gpointer     data);

G_GNUC_INTERNAL LrgCrumpleLook * _lrg_crumple_look_new  (LrgEntity3D        *car,
                                                         LrgCrumpleLookSkip  skip,
                                                         gpointer            data);
/* Gives the renderers their own meshes back. */
G_GNUC_INTERNAL void             _lrg_crumple_look_free (LrgCrumpleLook *self);

/* A wheel that was pushed out of its place: the sheet around it goes out of its way */
typedef struct
{
	gdouble at[3];             /* m, its middle in the car */
	gdouble first[2];          /* m along and up, where that was when the car was built */
	gdouble radius;
	gdouble half_width;
} LrgCrumpleWheel;

/* panes, in the order of @broken below */
enum
{
	LRG_CRUMPLE_WINDSCREEN,
	LRG_CRUMPLE_REAR_WINDOW,
	LRG_CRUMPLE_LEFT_WINDOWS,
	LRG_CRUMPLE_RIGHT_WINDOWS,
	LRG_CRUMPLE_PANES
};

/* Before each picture; only a comparison while the frame stays as it is.  The wheels are looked
 * at when the frame has changed.  @broken: 0 to 1 for each pane. */
G_GNUC_INTERNAL void             _lrg_crumple_look_set  (LrgCrumpleLook        *self,
                                                         LrgCrumple            *frame,
                                                         const LrgCrumpleWheel *wheels,
                                                         guint                  n_wheels,
                                                         const gdouble         *broken);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgCrumpleLook, _lrg_crumple_look_free)

G_END_DECLS
