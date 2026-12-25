/* lrg-impact.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgImpact: the sound of one thing hitting another, from what both are made
 * of, mass, size and speed.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgImpactMaterial:
 * @LRG_IMPACT_MATERIAL_PLASTER: plaster on a wall
 * @LRG_IMPACT_MATERIAL_TILE: ceramic tile on a screed
 * @LRG_IMPACT_MATERIAL_CONCRETE: concrete and stone
 * @LRG_IMPACT_MATERIAL_BRICK: brick
 * @LRG_IMPACT_MATERIAL_GYPSUM: a board on studs
 * @LRG_IMPACT_MATERIAL_WOOD: a panel or door
 * @LRG_IMPACT_MATERIAL_WOOD_FLOOR: boards on joists
 * @LRG_IMPACT_MATERIAL_METAL: steel
 * @LRG_IMPACT_MATERIAL_GLASS: a pane
 * @LRG_IMPACT_MATERIAL_SOIL: earth, sand, grass
 * @LRG_IMPACT_MATERIAL_CARPET: carpet on a hard floor
 * @LRG_IMPACT_MATERIAL_LINOLEUM: linoleum, vinyl, rubber
 * @LRG_IMPACT_MATERIAL_BRASS: casings
 * @LRG_IMPACT_MATERIAL_LEAD: bullets
 *
 * What something is made of, for how it sounds when it is hit.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_IMPACT_MATERIAL_PLASTER,
	LRG_IMPACT_MATERIAL_TILE,
	LRG_IMPACT_MATERIAL_CONCRETE,
	LRG_IMPACT_MATERIAL_BRICK,
	LRG_IMPACT_MATERIAL_GYPSUM,
	LRG_IMPACT_MATERIAL_WOOD,
	LRG_IMPACT_MATERIAL_WOOD_FLOOR,
	LRG_IMPACT_MATERIAL_METAL,
	LRG_IMPACT_MATERIAL_GLASS,
	LRG_IMPACT_MATERIAL_SOIL,
	LRG_IMPACT_MATERIAL_CARPET,
	LRG_IMPACT_MATERIAL_LINOLEUM,
	LRG_IMPACT_MATERIAL_BRASS,
	LRG_IMPACT_MATERIAL_LEAD
} LrgImpactMaterial;

LRG_AVAILABLE_IN_ALL
GType lrg_impact_material_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IMPACT_MATERIAL (lrg_impact_material_get_type ())

/**
 * LrgImpactBody:
 * @LRG_IMPACT_BODY_BLOCK: a compact lump: rubble, a crate, a tool
 * @LRG_IMPACT_BODY_SHARD: a flat piece: glass, tile
 * @LRG_IMPACT_BODY_CASING: a tube closed at one end
 * @LRG_IMPACT_BODY_BULLET: a bullet in flight
 *
 * The shape of what hits.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_IMPACT_BODY_BLOCK,
	LRG_IMPACT_BODY_SHARD,
	LRG_IMPACT_BODY_CASING,
	LRG_IMPACT_BODY_BULLET
} LrgImpactBody;

LRG_AVAILABLE_IN_ALL
GType lrg_impact_body_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IMPACT_BODY (lrg_impact_body_get_type ())

/**
 * LrgImpact:
 * @body: the shape of what hits
 * @material: what it is made of
 * @surface: what it hits
 * @mass: in kg
 * @size: in m: the edge of a block or shard, the diameter of a casing or
 *   bullet
 * @length: in m: of a casing or bullet
 * @wall: in m: thickness of a shard or of a casing's wall; of the walls of a
 *   block that is a box, 0 for a solid one
 * @speed: at which they meet, in m/s
 * @seed: which of its many sounds; the same number the same sound
 *
 * One blow.
 *
 * Since: 0.36
 */
typedef struct
{
	LrgImpactBody     body;
	LrgImpactMaterial material;
	LrgImpactMaterial surface;
	gdouble           mass;
	gdouble           size;
	gdouble           length;
	gdouble           wall;
	gdouble           speed;
	guint64           seed;
} LrgImpact;

LRG_AVAILABLE_IN_ALL
GType lrg_impact_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_IMPACT (lrg_impact_get_type ())

/**
 * lrg_impact_copy:
 * @self: an #LrgImpact
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgImpact * lrg_impact_copy (const LrgImpact *self);

/**
 * lrg_impact_free:
 * @self: (nullable): an #LrgImpact
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_impact_free (LrgImpact *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgImpact, lrg_impact_free)

/**
 * lrg_impact_init:
 * @self: (out caller-allocates): an #LrgImpact
 * @body: the shape of what hits
 * @material: what it is made of
 * @surface: what it hits
 *
 * Fills in something of the usual size: a 3 cm lump, a 4 cm shard, a 9 mm
 * casing or bullet, at 3 m/s (a bullet at 360 m/s).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_impact_init (LrgImpact         *self,
                      LrgImpactBody      body,
                      LrgImpactMaterial  material,
                      LrgImpactMaterial  surface);

/**
 * lrg_impact_material_from_name:
 * @name: (nullable): a name of an #LrgAirMaterial or
 *   #LrgDestructionMaterial, or any word that means one
 *
 * Returns: the nearest material; concrete when nothing fits
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgImpactMaterial lrg_impact_material_from_name (const gchar *name);

/**
 * lrg_impact_get_contact_time:
 * @self: an #LrgImpact
 *
 * How long the two touch: Hertz' time for two elastic bodies, or that of a
 * plastic dent where the softer one gives way.  Short is bright, long is
 * dull.
 *
 * Returns: seconds
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_impact_get_contact_time (const LrgImpact *self);

/**
 * lrg_impact_get_ring_frequency:
 * @self: an #LrgImpact
 *
 * The lowest note of the body itself: for a casing, its mouth going oval.
 *
 * Returns: Hz; 0 for a lump, which has none below 20 kHz
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_impact_get_ring_frequency (const LrgImpact *self);

/**
 * lrg_impact_synthesize:
 * @self: an #LrgImpact
 * @out_n_samples: (out): how many samples
 *
 * The sound: the air the body pushes while it is stopped, the surface moved
 * by the force, the notes of body and surface, and what breaks off under a
 * bullet.  Sizes and speeds without end are taken as the largest that make
 * sense; it is never longer than some 1.5 seconds.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal 1 m away at
 *   %LRG_AIR_PULSE_RATE, beginning at %LRG_AIR_PULSE_LEAD
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_impact_synthesize (const LrgImpact *self,
                                guint           *out_n_samples);

/**
 * lrg_impact_get_speed_through:
 * @self: a bullet and what it hits
 * @thickness: of that, along the flight, in m
 *
 * What is left of its speed behind a wall, a door, a pane.  Poncelet's rule:
 * the force is the face of the bullet times (H + rho v^2 / 2), H the pressure
 * the material yields at; the half is that of a round nose.  Bullets that
 * tumble, bend or fly apart are stopped sooner.
 *
 * Returns: m/s; 0 when it stays in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_impact_get_speed_through (const LrgImpact *self,
                                      gdouble          thickness);

/**
 * lrg_impact_get_depth:
 * @self: a bullet and what it hits
 *
 * How far it goes in before it stops, by the rule of
 * lrg_impact_get_speed_through().
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_impact_get_depth (const LrgImpact *self);

/**
 * lrg_impact_can_ricochet:
 * @self: a bullet
 * @grazing: angle between its flight and the surface, in radians
 *
 * Whether it glances off: below about 30 degrees on steel and stone, 10 on
 * wood and soil.  Rules of thumb of forensic work, not of one measurement.
 *
 * Returns: %TRUE when it flies on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_impact_can_ricochet (const LrgImpact *self,
                                  gdouble          grazing);

/**
 * lrg_impact_make_ricochet:
 * @self: a bullet
 * @speed: at which it flies on, in m/s
 * @out_n_samples: (out): how many samples
 *
 * The whine of a bent bullet that tumbles: eddies shed at 0.2 times its speed
 * over its width, swelling twice a turn.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal 1 m from the
 *   bullet at %LRG_AIR_PULSE_RATE
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_impact_make_ricochet (const LrgImpact *self,
                                   gdouble          speed,
                                   guint           *out_n_samples);

/**
 * lrg_impact_make_whine:
 * @self: a bullet that glanced off or went through
 * @speed: m/s it flies on with
 * @turning: radians a second it turns over with, as lrg_flight_get_turning() has it
 * @out_n_samples: (out): return location for the number of samples
 *
 * As lrg_impact_make_ricochet(), which takes some usual rate, for one whose turning is
 * known: the whine swells and fades twice in each turn.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal 1 m away, 48 kHz; free
 *   with g_free()
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_impact_make_whine (const LrgImpact *self,
                                gdouble          speed,
                                gdouble          turning,
                                guint           *out_n_samples);

G_END_DECLS
