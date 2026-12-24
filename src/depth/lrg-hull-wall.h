/* lrg-hull-wall.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullWall: a plate, a disc, a cylinder with frames or a sphere of some
 * material, and the pressure it holds, by the usual formulas for plates and
 * shells.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgHullMaterial LrgHullMaterial;

/**
 * LrgHullMaterial:
 * @density: kg/m3
 * @modulus: Young's, in pascal
 * @poisson: Poisson's ratio
 * @yield: stress at which it stays bent, in pascal; for what does not bend the
 *   stress at which it breaks
 * @ultimate: stress at which it tears, in pascal
 * @stretch: strain at which a wall of it tears at its seams, 0 for what breaks
 *   without bending first: glass, acrylic
 * @damping: loss factor of its vibrations, with what is bolted to it
 *
 * What a hull is made of.
 *
 * Since: 0.36
 */
struct _LrgHullMaterial
{
	gdouble density;
	gdouble modulus;
	gdouble poisson;
	gdouble yield;
	gdouble ultimate;
	gdouble stretch;
	gdouble damping;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_material_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_MATERIAL (lrg_hull_material_get_type ())

LRG_AVAILABLE_IN_ALL
LrgHullMaterial * lrg_hull_material_copy (const LrgHullMaterial *self);

LRG_AVAILABLE_IN_ALL
void lrg_hull_material_free (LrgHullMaterial *self);

/**
 * lrg_hull_material_init_preset:
 * @self: (out caller-allocates): the material to fill
 * @name: (nullable): "mild-steel", "high-tensile-steel", "hy-80", "hy-100",
 *   "titanium", "aluminium", "acrylic", "glass", "grp" or "oak"; %NULL is mild
 *   steel
 *
 * Returns: %FALSE for a name that is none, with mild steel in @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_material_init_preset (LrgHullMaterial *self,
                                        const gchar     *name);

/**
 * lrg_hull_material_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names
 *   lrg_hull_material_init_preset() knows
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_hull_material_list_presets (void);

/**
 * LrgHullShape:
 * @LRG_HULL_PLATE: flat, with four sides: bulkheads, doors, windows
 * @LRG_HULL_DISC: flat and round: hatches, portholes
 * @LRG_HULL_CYLINDER: a tube with frames
 * @LRG_HULL_SPHERE: a ball, or part of one
 *
 * The shape of an #LrgHullWall.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_HULL_PLATE,
	LRG_HULL_DISC,
	LRG_HULL_CYLINDER,
	LRG_HULL_SPHERE
} LrgHullShape;

LRG_AVAILABLE_IN_ALL
GType lrg_hull_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_SHAPE (lrg_hull_shape_get_type ())

typedef struct _LrgHullWall LrgHullWall;

/**
 * LrgHullWall:
 * @shape: what it is
 * @width: m of a plate; length of a cylinder between bulkheads
 * @height: m of a plate
 * @radius: m of a disc, cylinder or sphere, to the middle of the wall
 * @thickness: m
 * @spacing: m between frames or ribs, 0 for none.  Ribs of a plate go along
 *   its shorter side
 * @rib_height: m of a frame or rib, away from the wall
 * @rib_thickness: m of it along the wall
 * @clamped: whether plates and discs are welded in at their edge; otherwise
 *   they lie on it, as doors and windows do
 * @quality: how well it was made: 1 is round to half a hundredth of the radius
 *   and sound; a thin sphere with flaws is some 0.3
 * @material: what it is made of
 *
 * A wall between water and air.
 *
 * Since: 0.36
 */
struct _LrgHullWall
{
	LrgHullShape    shape;
	gdouble         width;
	gdouble         height;
	gdouble         radius;
	gdouble         thickness;
	gdouble         spacing;
	gdouble         rib_height;
	gdouble         rib_thickness;
	gboolean        clamped;
	gdouble         quality;
	LrgHullMaterial material;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_wall_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_WALL (lrg_hull_wall_get_type ())

LRG_AVAILABLE_IN_ALL
LrgHullWall * lrg_hull_wall_copy (const LrgHullWall *self);

LRG_AVAILABLE_IN_ALL
void lrg_hull_wall_free (LrgHullWall *self);

/**
 * lrg_hull_wall_init:
 * @self: (out caller-allocates): the wall to fill
 * @shape: its shape
 * @size: its radius, or both sides of a plate; a cylinder is four times as long
 * @thickness: m
 * @material: (nullable): a preset of #LrgHullMaterial
 *
 * A sound wall, welded in, without ribs.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_wall_init (LrgHullWall  *self,
                         LrgHullShape  shape,
                         gdouble       size,
                         gdouble       thickness,
                         const gchar  *material);

typedef struct _LrgHullStrength LrgHullStrength;

/**
 * LrgHullStrength:
 * @yield: pascal at which it begins to stay bent
 * @buckling: pascal at which a perfect shell of a material that never yields
 *   buckles between its frames; 0 for flat walls
 * @overall: the same for shell and frames together, 0 without frames; for a
 *   plate the pressure that bends its ribs for good
 * @collapse: pascal from outside at which it fails
 * @burst: pascal from inside at which it fails; for flat walls the same
 * @opening: m2 of the hole it then has
 *
 * What an #LrgHullWall holds.
 *
 * Since: 0.36
 */
struct _LrgHullStrength
{
	gdouble yield;
	gdouble buckling;
	gdouble overall;
	gdouble collapse;
	gdouble burst;
	gdouble opening;
};

LRG_AVAILABLE_IN_ALL
GType lrg_hull_strength_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_STRENGTH (lrg_hull_strength_get_type ())

LRG_AVAILABLE_IN_ALL
LrgHullStrength * lrg_hull_strength_copy (const LrgHullStrength *self);

LRG_AVAILABLE_IN_ALL
void lrg_hull_strength_free (LrgHullStrength *self);

/**
 * lrg_hull_wall_get_strength:
 * @self: an #LrgHullWall
 * @out: (out caller-allocates): what it holds
 *
 * Cylinders: von Mises' pressure between frames, Bryant's for shell and frames
 * together, yield by Wilson, and the lower curve of BS 5500 between them.
 * Spheres: Zoelly's pressure less three tenths (Krenzke), and yield.  Flat
 * walls: Timoshenko's plates, and torn skins where the material stretches.
 * docs/modules/depth/walls.org has them with their checks.
 *
 * Returns: %FALSE for a wall that is none (a size of 0, a number that is
 *   none), with zeros in @out
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_wall_get_strength (const LrgHullWall *self,
                                     LrgHullStrength   *out);

/**
 * lrg_hull_wall_get_deflection:
 * @self: an #LrgHullWall
 * @pressure: pascal
 *
 * How far its middle, or the skin of a shell, goes in while it is elastic.
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_wall_get_deflection (const LrgHullWall *self,
                                      gdouble            pressure);

/**
 * lrg_hull_wall_get_frequency:
 * @self: an #LrgHullWall
 * @m: half waves along the longer side of a bay, from 1
 * @n: half waves along its shorter side, from 1
 * @water: kg/m3 of the liquid on one side of it, 0 for air
 * @load: the pressure on it against @buckling of #LrgHullStrength, 0 to 1: what
 *   is about to buckle rings low
 *
 * The notes of the piece between ribs, held at its edges (Warburton 1954),
 * with the liquid that swings along.
 *
 * Returns: Hz
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_wall_get_frequency (const LrgHullWall *self,
                                     guint              m,
                                     guint              n,
                                     gdouble            water,
                                     gdouble            load);

/**
 * lrg_hull_wall_get_cycles:
 * @self: an #LrgHullWall
 * @pressure: pascal that come and go
 *
 * How often a weld of it takes that before it cracks: curve D of DNV-RP-C203
 * for steel, 10^12.164 / S^3, with S the change of stress in MPa.
 *
 * Returns: a number of dives
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hull_wall_get_cycles (const LrgHullWall *self,
                                  gdouble            pressure);

G_END_DECLS
