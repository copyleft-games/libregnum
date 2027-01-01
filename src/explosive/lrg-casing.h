/* lrg-casing.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"
#include "../substance/lrg-failure.h"

G_BEGIN_DECLS

/**
 * LRG_EXPLOSIVE_SYSTEM_FRAGMENTS:
 *
 * The part `fragments`: the casing of a charge breaks up, and each larger piece flies, hits and
 * goes through things as a bullet does.  Without it there is only the blast.
 *
 * Since: 0.55
 */
#define LRG_EXPLOSIVE_SYSTEM_FRAGMENTS "fragments"

/**
 * LrgCasingShape:
 * @LRG_CASING_SHAPE_BALL: pieces go to all sides
 * @LRG_CASING_SHAPE_TUBE: along Y: most of them go out sideways
 *
 * What a charge is in.
 *
 * Since: 0.55
 */
typedef enum
{
	LRG_CASING_SHAPE_BALL,
	LRG_CASING_SHAPE_TUBE
} LrgCasingShape;

LRG_AVAILABLE_IN_ALL
GType lrg_casing_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CASING_SHAPE (lrg_casing_shape_get_type ())

/**
 * LrgCasing:
 * @shape: ball or tube
 * @mass: kg of it, 0 for none
 * @piece: g that a piece weighs in the mean
 * @even: whether all pieces weigh the same, as where a casing is made to break so
 * @density: kg/m3
 *
 * The shell round a charge in a game.
 *
 * Since: 0.55
 */
typedef struct
{
	LrgCasingShape shape;
	gdouble        mass;
	gdouble        piece;
	gboolean       even;
	gdouble        density;
} LrgCasing;

/**
 * LrgFragment:
 * @mass: kg
 * @speed: m/s that it begins with
 * @way: (array fixed-size=3): where to, of length 1
 * @reach: m on which the air takes it down to 1 / e of its speed
 *
 * A piece of a casing.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble mass;
	gdouble speed;
	gdouble way[3];
	gdouble reach;
} LrgFragment;

/**
 * lrg_casing_init:
 * @self: (out caller-allocates): the casing
 * @name: "hand-grenade", "shell-105" or "none"
 *
 * Returns: whether there is one of that name
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_casing_init (LrgCasing   *self,
                          const gchar *name);

/**
 * lrg_casing_get_speed:
 * @self: a casing
 * @explosive: as in lrg_blast_get_equivalence()
 * @charge: kg of it within
 *
 * Gurney's law (1943): how fast the pieces leave, by how heavy the casing is against what is in it.
 *
 * Returns: m/s
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_casing_get_speed (const LrgCasing *self,
                              const gchar     *explosive,
                              gdouble          charge);

/**
 * lrg_casing_break:
 * @self: a casing
 * @explosive: as in lrg_blast_get_equivalence()
 * @charge: kg of it within
 * @seed: the same one gives the same pieces
 * @out: (out caller-allocates) (array length=n_out): the heaviest pieces, the heaviest first
 * @n_out: how many @out has room for
 * @out_all: (out) (optional): how many there are in all, most of them dust
 *
 * Mott's law (1943) for how many pieces there are of each weight.
 *
 * Returns: how many are in @out
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
guint lrg_casing_break (const LrgCasing *self,
                        const gchar     *explosive,
                        gdouble          charge,
                        guint64          seed,
                        LrgFragment     *out,
                        guint            n_out,
                        guint           *out_all);

/**
 * lrg_casing_init_jet:
 * @load: (out caller-allocates): what flies
 * @steel: m of armour steel that it goes through; 0.001 to 2
 *
 * What a shaped charge throws, for a game: how deep it gets is said, not worked out from the
 * charge.  It is a slug that never breaks, just as heavy as the law for bullets needs for that
 * depth; in all else it goes as deep as that law says.  A real jet is thinner and faster and leaves
 * a narrower hole.
 *
 * Returns: %FALSE for a depth that cannot be, or when `armour-steel` is not in the library
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_casing_init_jet (LrgLoad *load,
                              gdouble  steel);

G_END_DECLS
