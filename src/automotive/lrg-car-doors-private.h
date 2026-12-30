/* lrg-car-doors-private.h - doors, bonnet and boot of a model that open
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

typedef enum
{
	LRG_CAR_DOOR_LEFT,
	LRG_CAR_DOOR_RIGHT,
	LRG_CAR_DOOR_REAR_LEFT,
	LRG_CAR_DOOR_REAR_RIGHT,
	LRG_CAR_DOOR_BONNET,
	LRG_CAR_DOOR_BOOT,
	LRG_CAR_DOOR_LAST
} LrgCarDoor;

typedef struct
{
	gdouble      wants[LRG_CAR_DOOR_LAST];    /* 0 shut to 1 open */
	gdouble      is[LRG_CAR_DOOR_LAST];
	/* to look at */
	gboolean     moved[LRG_CAR_DOOR_LAST];    /* it has been drawn other than shut */
	LrgEntity3D *parts[LRG_CAR_DOOR_LAST];    /* weak */
	gfloat       rest[LRG_CAR_DOOR_LAST][4];
} LrgCarDoors;

/* also the names of their entities */
G_GNUC_INTERNAL const gchar * _lrg_car_door_get_name (guint door);
/* LRG_CAR_DOOR_LAST for another name */
G_GNUC_INTERNAL guint         _lrg_car_door_find     (const gchar *name);
/* whether any is open, or is about to be */
G_GNUC_INTERNAL gboolean      _lrg_car_doors_are_any (const LrgCarDoors *self);
G_GNUC_INTERNAL void          _lrg_car_doors_step    (LrgCarDoors *self,
                                                      gdouble      seconds);
G_GNUC_INTERNAL void          _lrg_car_doors_find    (LrgCarDoors *self,
                                                      LrgEntity3D *car);
/* shuts them, to look at, and forgets their entities */
G_GNUC_INTERNAL void          _lrg_car_doors_drop    (LrgCarDoors *self);
G_GNUC_INTERNAL void          _lrg_car_doors_put     (LrgCarDoors *self);
G_GNUC_INTERNAL void          _lrg_car_doors_save    (const LrgCarDoors *self,
                                                      LrgStateBuffer    *buffer);
G_GNUC_INTERNAL gboolean      _lrg_car_doors_load    (LrgCarDoors    *self,
                                                      LrgStateBuffer *buffer,
                                                      GError        **error);

G_END_DECLS
