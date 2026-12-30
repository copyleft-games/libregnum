/* lrg-crash-rules-private.h - what a crash breaks in a car, by where it is
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lines, wires, the radiator and the tank are bolted to the frame.  Each rule says where
 * one of them is and how far the frame may move there until it breaks.  Doors and panes sit
 * in the cell, which does not move: they go by how short a whole zone got.
 */

#pragma once

#include "lrg-car-system-private.h"
#include "lrg-crumple.h"

G_BEGIN_DECLS

/* zones of the frame of a car, in the order in which they are made */
typedef enum
{
	LRG_CRASH_FRONT,
	LRG_CRASH_REAR,
	LRG_CRASH_LEFT,
	LRG_CRASH_RIGHT,
	LRG_CRASH_ZONES
} LrgCrashZone;

typedef struct
{
	gchar    *name;        /* a fault: "cooling/radiator", "body/door-left" */
	gint      zone;        /* LrgCrashZone, or -1: by @at */
	gdouble   at[3];       /* m, in the car */
	gdouble   gives;       /* m that do nothing yet */
	gdouble   gone;        /* m at which it is as broken as can be */
} LrgCrashRule;

typedef struct
{
	LrgCrashRule *rules;
	guint         n_rules;
	gchar       **names;   /* each once, in the order of the rules */
	guint         n_names;
	guint        *of;      /* for each rule, the index of its name */
	gint          refs;
} LrgCrashRules;

/* `breaks:' of `crumple:'; @node NULL: only the usual ones.  NULL with an error in @rd. */
G_GNUC_INTERNAL LrgCrashRules * _lrg_crash_rules_read (TerrainReader             *rd,
                                                       YamlNode                  *node,
                                                       const LrgMotorVehicleSpec *spec);
G_GNUC_INTERNAL LrgCrashRules * _lrg_crash_rules_ref  (LrgCrashRules *self);
G_GNUC_INTERNAL void            _lrg_crash_rules_unref (LrgCrashRules *self);
/* -1 when there is no such name */
G_GNUC_INTERNAL gint            _lrg_crash_rules_find (const LrgCrashRules *self,
                                                       const gchar         *name);
/* @out: 0 to 1 for each name, by how @frame is now */
G_GNUC_INTERNAL void            _lrg_crash_rules_look (const LrgCrashRules *self,
                                                       LrgCrumple          *frame,
                                                       gdouble             *out);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgCrashRules, _lrg_crash_rules_unref)

G_END_DECLS
