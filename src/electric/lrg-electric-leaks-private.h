/* lrg-electric-leaks-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Where the wiring of a level is wet: current that goes through water from bare metal to
 * bare metal and into the ground, and along wet things.
 */

#pragma once

#include "lrg-electric-part.h"
#include "lrg-wiring.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _LrgElectricLeaks LrgElectricLeaks;

G_GNUC_INTERNAL LrgElectricLeaks * _lrg_electric_leaks_new  (LrgWiring *wiring);
G_GNUC_INTERNAL void               _lrg_electric_leaks_free (LrgElectricLeaks *self);

/* Whether _lrg_electric_leaks_step() will look at the parts: else it takes NULL for them. */
G_GNUC_INTERNAL gboolean _lrg_electric_leaks_is_due (LrgElectricLeaks *self,
                                                     gdouble           step);
/* Before each step of the wiring: every tenth of a second looks at what is wet of @parts,
 * which are those of the wiring in the order of the level.  @soil: its ohm metres.  TRUE
 * when it has looked. */
G_GNUC_INTERNAL gboolean _lrg_electric_leaks_step  (LrgElectricLeaks *self,
                                                    LrgWorld3D       *world,
                                                    GPtrArray        *parts,
                                                    gdouble           soil,
                                                    gdouble           step);
/* Everything dry. */
G_GNUC_INTERNAL void     _lrg_electric_leaks_clear (LrgElectricLeaks *self);
/* Which live water is at @at, G_MAXUINT for none; the number is good until the next look. */
G_GNUC_INTERNAL guint    _lrg_electric_leaks_find  (LrgElectricLeaks *self,
                                                    LrgWorld3D       *world,
                                                    const gfloat     *at);
G_GNUC_INTERNAL guint    _lrg_electric_leaks_get_node (LrgElectricLeaks *self,
                                                       guint             pool);
/* How many volts more there are at @at than its node has. */
G_GNUC_INTERNAL gdouble  _lrg_electric_leaks_get_volts (LrgElectricLeaks *self,
                                                        guint             pool,
                                                        const gfloat     *at);
/* From where most current comes into the water at @at. */
G_GNUC_INTERNAL gboolean _lrg_electric_leaks_aim   (LrgElectricLeaks *self,
                                                    guint             pool,
                                                    const gfloat     *at,
                                                    gfloat           *out);
/* Amperes that a part loses to water, and over its wet surface. */
G_GNUC_INTERNAL gdouble  _lrg_electric_leaks_get   (LrgElectricLeaks *self,
                                                    const gchar      *part);

/* The numbers of nodes and resistors stay those of the circuit's state. */
G_GNUC_INTERNAL void     _lrg_electric_leaks_save  (LrgElectricLeaks *self,
                                                    LrgStateBuffer   *buffer);
/* A new one, %NULL when it is damaged. */
G_GNUC_INTERNAL LrgElectricLeaks * _lrg_electric_leaks_load (LrgWiring      *wiring,
                                                             LrgStateBuffer *buffer);

G_END_DECLS
