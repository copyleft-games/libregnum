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
#include "lrg-appliance-component.h"
#include "../air/lrg-air-flow.h"
#include "../destruction/lrg-damage-event.h"
#include "../destruction/lrg-fire-system.h"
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
	ELECTRIC_CURVE = 1 << 16,
	ELECTRIC_TIGHT = 1 << 17,           /* all have it */
	ELECTRIC_CONTROL = 1 << 18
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

/* Another number once any part came into a wiring, left one or was plugged in anew. */
G_GNUC_INTERNAL guint64         _lrg_electric_part_get_changes (void);
G_GNUC_INTERNAL void            _lrg_electric_part_note_change (void);
/* Whether it is a part of @wiring that has a number there. */
G_GNUC_INTERNAL gboolean        _lrg_electric_part_has_id_in (LrgElectricPartComponent *self,
                                                              LrgWiring                *wiring);
/* Whether it is in @wiring as it should be; else it has to join it. */
G_GNUC_INTERNAL gboolean        _lrg_electric_part_is_in    (LrgElectricPartComponent *self,
                                                             LrgWiring                *wiring);
G_GNUC_INTERNAL void            _lrg_electric_part_join     (LrgElectricPartComponent *self,
                                                             LrgWiring                *wiring,
                                                             const gchar              *name);
G_GNUC_INTERNAL void            _lrg_electric_part_leave    (LrgElectricPartComponent *self);
/* After the wiring was given another state: finds its number again. */
G_GNUC_INTERNAL void            _lrg_electric_part_refind   (LrgElectricPartComponent *self);
/* Leaves for good and not only to be made anew. */
G_GNUC_INTERNAL void _lrg_electric_part_release (LrgElectricPartComponent *self);
G_GNUC_INTERNAL void _lrg_electric_part_get_property (GObject    *object,
                                                      guint       prop_id,
                                                      GValue     *value,
                                                      GParamSpec *pspec);
G_GNUC_INTERNAL void _lrg_electric_part_set_property (GObject      *object,
                                                      guint         prop_id,
                                                      const GValue *value,
                                                      GParamSpec   *pspec);
/* Gives an appliance what it had when a state was saved; NULL: none. */
G_GNUC_INTERNAL void _lrg_appliance_put_power (LrgApplianceComponent *self,
                                               const LrgPower        *power);
/* Whether from or to was set since this was last asked. */
G_GNUC_INTERNAL gboolean _lrg_electric_part_take_plugged (LrgElectricPartComponent *self);

G_GNUC_INTERNAL const gchar *   _lrg_electric_part_get_name (LrgElectricPartComponent *self);
G_GNUC_INTERNAL void            _lrg_electric_part_opened   (LrgElectricPartComponent *self,
                                                             const gchar              *name);

G_GNUC_INTERNAL void            _lrg_electric_part_harmed   (LrgElectricPartComponent *self,
                                                             guint                     harm);
G_GNUC_INTERNAL void            _lrg_electric_part_spark    (LrgElectricPartComponent *self,
                                                             const gfloat             *at,
                                                             gdouble                   joules);
/* What it is in the wiring, or was described as. */
G_GNUC_INTERNAL void _lrg_electric_part_get_now (LrgElectricPartComponent *self, LrgWiringPart *out);

/* ----- Cables in a level ----- */

/* What it knows of the way it was laid; part of a rollback state. */
typedef struct
{
	gboolean known;
	guint32  held;                /* which of its first 32 points were in or on something */
	gdouble  laid;                /* m along its way then */
} LrgWireLaid;

G_GNUC_INTERNAL const LrgWireLaid * _lrg_wire_get_laid (LrgWireComponent  *self);
G_GNUC_INTERNAL void                _lrg_wire_set_laid (LrgWireComponent  *self,
                                                        const LrgWireLaid *laid);
/* Whether _lrg_wire_look() would find nothing and change nothing, as long as nothing
 * was shaken. */
G_GNUC_INTERNAL gboolean            _lrg_wire_is_calm  (LrgWireComponent  *self);
/* Before a step: whether it was torn, or lost its hold when @shaken.  With @more there is
 * something new in the level that it may be fastened to.  0: nothing new. */
G_GNUC_INTERNAL guint               _lrg_wire_look     (LrgWireComponent  *self,
                                                        gboolean           shaken,
                                                        gboolean           more);
/* Something struck in the level. */
G_GNUC_INTERNAL guint               _lrg_wire_strike   (LrgWireComponent     *self,
                                                        const LrgDamageEvent *event);
/* Where it is at a share of its length from its inlet, whole or in two pieces. */
G_GNUC_INTERNAL void                _lrg_wire_get_at   (LrgWireComponent  *self,
                                                        gdouble            share,
                                                        gfloat            *out);
/* The place of it that is next to the upright line from @low to @high; metres between them. */
G_GNUC_INTERNAL gdouble             _lrg_wire_get_near  (LrgWireComponent *self,
                                                         const gfloat     *low,
                                                         gfloat            high,
                                                         gfloat           *out,
                                                         gdouble          *share);
/* How warm it is around it: the hottest of three places. */
G_GNUC_INTERNAL gdouble             _lrg_wire_get_warmth (LrgWireComponent *self,
                                                          LrgFireSystem    *fire,
                                                          LrgAirFlow       *air,
                                                          gdouble           least);

G_END_DECLS
