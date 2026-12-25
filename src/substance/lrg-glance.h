/* lrg-glance.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGlance: what follows when something comes at a face at a slant: it ploughs a groove
 * and is thrown out of it, skims, springs off, breaks up along it, or does not glance off
 * at all.  Two materials and a shape decide, whether it is a bullet on a wall, a splinter
 * on a plate or a pebble on a pond.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ballistics.h"
#include "lrg-failure.h"
#include "lrg-flight.h"
#include "lrg-touch.h"

G_BEGIN_DECLS

typedef struct _LrgGlanceCase LrgGlanceCase;

/**
 * LrgGlanceCase:
 * @load: what comes; its #LrgLoad.angle is that from the normal of the face, its
 *   #LrgLoad.strength what its body flows at, 0 for something that does not
 * @comes: what it is made of, as far as touching goes
 * @struck: the same of the face
 * @ask: (scope forever): who knows the other numbers of the face
 * @substance: (nullable): given to @ask
 * @temperature: K of the face
 * @wetness: kg by kg of it
 * @liquid: it is a liquid: only its weight throws anything off
 * @thickness: m of it, 0 for as thick as one likes
 * @limit: m/s straight on that get through it, 0 when nothing does: what comes with more
 *   than that into the face goes through and not along
 * @friction: sliding of the two when that was measured, else %NAN
 * @gravity: m/s2 into the face
 * @rules: (nullable): constants, %NULL for the real ones
 *
 * What a law of glancing is asked about.
 *
 * Since: 0.37
 */
struct _LrgGlanceCase
{
	LrgLoad              load;
	LrgTouchSide         comes;
	LrgTouchSide         struck;
	LrgSubstanceAskFunc  ask;
	gpointer             substance;
	gdouble              temperature;
	gdouble              wetness;
	gboolean             liquid;
	gdouble              thickness;
	gdouble              limit;
	gdouble              friction;
	gdouble              gravity;
	const LrgBallistics *rules;
};

LRG_AVAILABLE_IN_ALL
GType lrg_glance_case_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLANCE_CASE (lrg_glance_case_get_type ())

/**
 * lrg_glance_case_init:
 * @self: (out caller-allocates): an #LrgGlanceCase
 * @load: what comes, with its angle
 * @comes: (nullable): the name of a material of the library; %NULL for a jacketed bullet
 * @struck: the name of a material of the library, or "water"
 * @thickness: m of what is struck, 0 for as thick as one likes
 *
 * Fills in what the library knows of the two, their friction from its pairs.
 *
 * Returns: %FALSE when there is no such material
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_glance_case_init (LrgGlanceCase *self,
                               const LrgLoad *load,
                               const gchar   *comes,
                               const gchar   *struck,
                               gdouble        thickness);

/**
 * lrg_glance_case_get_resistance:
 * @self: an #LrgGlanceCase
 *
 * How hard the face is against something small and fast that ploughs through it: for
 * wood, metal, stone and grains by the same laws as #LrgFailurePanel, or what its file
 * says as `plough-resistance`.
 *
 * Returns: Pa, 0 for a liquid
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glance_case_get_resistance (const LrgGlanceCase *self);

/**
 * LrgGlanceWay:
 * @LRG_GLANCE_WAY_NONE: it does not glance off: it stays, or goes in
 * @LRG_GLANCE_WAY_SPRING: neither is marked for good, or only what comes: it springs or
 *   slides off
 * @LRG_GLANCE_WAY_PLOUGH: it dug a groove and came out of it
 * @LRG_GLANCE_WAY_SKIM: thrown off by the weight of a liquid
 * @LRG_GLANCE_WAY_BREAK: some or all of it broke up on the face
 *
 * How something left a face.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_GLANCE_WAY_NONE,
	LRG_GLANCE_WAY_SPRING,
	LRG_GLANCE_WAY_PLOUGH,
	LRG_GLANCE_WAY_SKIM,
	LRG_GLANCE_WAY_BREAK
} LrgGlanceWay;

LRG_AVAILABLE_IN_ALL
GType lrg_glance_way_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLANCE_WAY (lrg_glance_way_get_type ())

typedef struct _LrgGlance LrgGlance;

/**
 * LrgGlance:
 * @way: how it went
 * @rise: radians between the face and the way it leaves
 * @speed: m/s it leaves with
 * @depth: m it was in the face
 * @length: m of the groove or smear
 * @width: m of it
 * @mass_out: kg of it that leave in one piece
 * @mass_broken: kg that leave as fragments
 * @diameter_out: m across it now, seen from its front
 * @length_out: m of it now
 * @arm: m before its middle that the face pushed
 * @across: N s it was pushed off the face with
 * @along: N s that rubbing and ploughing took along the face
 * @energy_in: J it came with
 * @energy_face: J that the face took
 * @energy_self: J that bending and breaking it took
 * @energy_broken: J of motion in its fragments
 * @energy_out: J of motion in the rest of it
 *
 * What became of it.  The energies after @energy_in add up to it.
 *
 * Since: 0.37
 */
struct _LrgGlance
{
	LrgGlanceWay way;
	gdouble      rise;
	gdouble      speed;
	gdouble      depth;
	gdouble      length;
	gdouble      width;
	gdouble      mass_out;
	gdouble      mass_broken;
	gdouble      diameter_out;
	gdouble      length_out;
	gdouble      arm;
	gdouble      across;
	gdouble      along;
	gdouble      energy_in;
	gdouble      energy_face;
	gdouble      energy_self;
	gdouble      energy_broken;
	gdouble      energy_out;
};

LRG_AVAILABLE_IN_ALL
GType lrg_glance_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GLANCE (lrg_glance_get_type ())

/**
 * LrgGlanceFunc:
 * @about: what is asked about
 * @glance: empty but for what comes, which stays; to be filled
 * @user_data: as it was registered
 *
 * A law of glancing.  Energies and momentum are settled by who calls: a law need not add
 * them up, and cannot make any.  It is called on any thread.
 *
 * Returns: %FALSE when it does not apply: the next one is asked
 *
 * Since: 0.37
 */
typedef gboolean (*LrgGlanceFunc) (const LrgGlanceCase *about,
                                   LrgGlance           *glance,
                                   gpointer             user_data);

/**
 * lrg_glance_case_strike:
 * @self: an #LrgGlanceCase
 * @glance: (out caller-allocates): what became of it
 *
 * Asks the laws, the newest first.
 *
 * Returns: whether it glances off
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_glance_case_strike (const LrgGlanceCase *self,
                                 LrgGlance           *glance);

/**
 * lrg_glance_case_find_critical:
 * @self: an #LrgGlanceCase, whatever its angle
 *
 * The steepest angle at which it still glances off in one piece, in what is soft, or
 * begins to break up, on what is hard: what tests of ricochets call critical.
 *
 * Returns: radians from the face
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_glance_case_find_critical (const LrgGlanceCase *self);

/**
 * lrg_glance_register:
 * @name: of the law
 * @func: (scope notified): the law
 * @user_data: for @func
 * @destroy: (nullable): for @user_data
 *
 * Adds a law that is asked before those there are, or takes the place of the one of that
 * name.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_glance_register (const gchar    *name,
                          LrgGlanceFunc   func,
                          gpointer        user_data,
                          GDestroyNotify  destroy);

/**
 * lrg_glance_unregister:
 * @name: of a law
 *
 * The engine's own cannot be taken away, only be answered before.
 *
 * Returns: whether there was one
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_glance_unregister (const gchar *name);

/**
 * lrg_glance_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): their names, in the order they are
 *   asked; the last, "groove", is the engine's
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_glance_list (void);

/**
 * lrg_flight_glance:
 * @self: an #LrgFlight as it comes
 * @about: the case; its load and angle are filled in from @self
 * @normal: (array fixed-size=3): out of the face
 * @glance: (out caller-allocates): what became of it
 * @fragments: (nullable) (element-type LrgFlight): gets what broke off it, each on its own
 *   way close along the face
 *
 * Something flies against a face.  Where it glances off, @self is then what leaves: its
 * way, its speed, its shape, and how the push of the face made it turn over.
 *
 * Returns: whether it glances off
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flight_glance (LrgFlight     *self,
                            LrgGlanceCase *about,
                            const gdouble *normal,
                            LrgGlance     *glance,
                            GArray        *fragments);

G_END_DECLS
