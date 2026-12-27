/* lrg-electric-part-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the wiring of a level and its parts know of each other.
 */

#pragma once

#include "lrg-electric-component.h"
#include "lrg-electric-part.h"
#include "lrg-wiring-private.h"

G_BEGIN_DECLS

typedef enum
{
	ELECTRIC_CLOSED = 1 << 0,
	ELECTRIC_VOLTS = 1 << 1,
	ELECTRIC_OHMS = 1 << 2,
	ELECTRIC_HERTZ = 1 << 3,
	ELECTRIC_AMPS = 1 << 4,
	ELECTRIC_WATTS = 1 << 5,
	ELECTRIC_EARTHED = 1 << 6,
	ELECTRIC_POWER_FACTOR = 1 << 7,
	ELECTRIC_RATIO = 1 << 8,
	ELECTRIC_WATT_HOURS = 1 << 9,
	ELECTRIC_LEVEL = 1 << 10,
	ELECTRIC_LENGTH = 1 << 11,
	ELECTRIC_AREA = 1 << 12,
	ELECTRIC_CORES = 1 << 13,
	ELECTRIC_STUFF = 1 << 14,           /* conductor and insulation */
	ELECTRIC_COOLING = 1 << 15,
	ELECTRIC_CURVE = 1 << 16
} ElectricProps;

/* Properties of its own that a class adds begin with this number. */
#define ELECTRIC_OWN_PROPS 32

/* In class_init: the usual handlers, and those of the properties in @which.  @kind has
 * their first values. */
G_GNUC_INTERNAL void _lrg_electric_part_install (GObjectClass  *klass,
                                                 LrgWiringKind  kind,
                                                 ElectricProps  which);
/* In init. */
G_GNUC_INTERNAL void _lrg_electric_part_begin   (LrgElectricPartComponent *self,
                                                 LrgWiringKind             kind);
/* What it was described as; whoever changes it says so with the second. */
G_GNUC_INTERNAL LrgWiringPart * _lrg_electric_part_get_part (LrgElectricPartComponent *self);
G_GNUC_INTERNAL void            _lrg_electric_part_changed  (LrgElectricPartComponent *self);

/* The entity that @name means in the level of @self, with or without a side. */
G_GNUC_INTERNAL LrgEntity3D *   _lrg_electric_part_find_end (LrgElectricPartComponent *self,
                                                             const gchar              *name);

/* ----- For LrgElectricComponent ----- */

/* Whether it is in @wiring as it should be; else it has to join it. */
G_GNUC_INTERNAL gboolean        _lrg_electric_part_is_in    (LrgElectricPartComponent *self,
                                                             LrgWiring                *wiring);
G_GNUC_INTERNAL void            _lrg_electric_part_join     (LrgElectricPartComponent *self,
                                                             LrgWiring                *wiring,
                                                             const gchar              *name);
G_GNUC_INTERNAL void            _lrg_electric_part_leave    (LrgElectricPartComponent *self);
/* After the wiring was given another state: finds its number again. */
G_GNUC_INTERNAL void            _lrg_electric_part_refind   (LrgElectricPartComponent *self);
/* Whether from or to was set since this was last asked. */
G_GNUC_INTERNAL gboolean _lrg_electric_part_take_plugged (LrgElectricPartComponent *self);

G_GNUC_INTERNAL const gchar *   _lrg_electric_part_get_name (LrgElectricPartComponent *self);
G_GNUC_INTERNAL void            _lrg_electric_part_opened   (LrgElectricPartComponent *self,
                                                             const gchar              *name);

G_END_DECLS
