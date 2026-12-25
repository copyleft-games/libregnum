/* lrg-liquid-field.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidField: anything that knows where liquid stands: its surface, how it
 * moves and how heavy it is at a point.  Bodies, sounds and hearing ask it.
 * LrgLiquidBasin is the simple one: still or evenly flowing liquid in a box or
 * in an #LrgWaterComponent, waves included.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/components/lrg-water-component.h"
#include "lrg-liquid.h"

G_BEGIN_DECLS

typedef struct _LrgLiquidSample LrgLiquidSample;

/**
 * LrgLiquidSample:
 * @surface: height of the surface above or below the point, world y
 * @floor: height of the ground below it
 * @velocity: (array fixed-size=3): of the liquid, m/s
 * @density: kg/m3
 * @viscosity: Pa s
 * @excess: how much higher the surface is than the pressure at the point tells,
 *   in metres of the liquid: 0 in still and in shallow liquid; deep under the
 *   crest of a wave nearly the height of the crest
 * @acceleration: (array fixed-size=3): of the liquid, m/s2, 0 unless a field knows
 *   it
 *
 * Liquid at a point.  The point is in it when it lies between @floor and
 * @surface.
 *
 * Since: 0.36
 */
struct _LrgLiquidSample
{
	gfloat surface;
	gfloat floor;
	gfloat velocity[3];
	gfloat density;
	gfloat viscosity;
	gfloat excess;
	gfloat acceleration[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_sample_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_SAMPLE (lrg_liquid_sample_get_type ())

/**
 * lrg_liquid_sample_copy:
 * @self: (nullable): a #LrgLiquidSample
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_sample_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidSample * lrg_liquid_sample_copy (const LrgLiquidSample *self);

/**
 * lrg_liquid_sample_free:
 * @self: (transfer full) (nullable): a #LrgLiquidSample
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_sample_free (LrgLiquidSample *self);

typedef struct _LrgLiquidFloater LrgLiquidFloater;

/**
 * LrgLiquidFloater:
 * @point: (array fixed-size=3): its middle
 * @half: (array fixed-size=2): half of its length and of its width, metres
 * @heading: where its length points, radians from x towards z
 * @volume: m3 it displaces
 * @waterplane: m2 of the cut that the surface makes through it, 0 for one that is
 *   under water altogether
 * @tilt: (array fixed-size=2): how much its deck rises along x and along z, metres
 *   a metre
 * @next_volume: the volume at the end of the step that begins
 * @next_tilt: (array fixed-size=2): the tilt then, against liquid that slants as
 *   it does now
 *
 * How a body lies in a liquid, seen from above.
 *
 * Since: 0.36
 */
struct _LrgLiquidFloater
{
	gfloat point[3];
	gfloat half[2];
	gfloat heading;
	gfloat volume;
	gfloat waterplane;
	gfloat tilt[2];
	gfloat next_volume;
	gfloat next_tilt[2];
};

LRG_AVAILABLE_IN_ALL
GType lrg_liquid_floater_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIQUID_FLOATER (lrg_liquid_floater_get_type ())

/**
 * lrg_liquid_floater_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_liquid_floater_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidFloater * lrg_liquid_floater_copy (const LrgLiquidFloater *self);

/**
 * lrg_liquid_floater_free:
 * @self: (nullable) (transfer full): an #LrgLiquidFloater
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_floater_free (LrgLiquidFloater *self);

#define LRG_TYPE_LIQUID_FIELD (lrg_liquid_field_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgLiquidField, lrg_liquid_field, LRG, LIQUID_FIELD, GObject)

/**
 * LrgLiquidFieldInterface:
 * @parent_iface: the parent interface
 * @sample: see lrg_liquid_field_sample()
 * @push: (nullable): see lrg_liquid_field_push()
 * @hold: (nullable): see lrg_liquid_field_hold()
 * @sample_for: (nullable): see lrg_liquid_field_sample_for()
 *
 * What an #LrgLiquidField implements.
 *
 * Since: 0.36
 */
struct _LrgLiquidFieldInterface
{
	GTypeInterface parent_iface;

	gboolean (*sample) (LrgLiquidField  *self,
	                    const gfloat    *point,
	                    LrgLiquidSample *out);
	void     (*push)   (LrgLiquidField  *self,
	                    const gfloat    *point,
	                    gfloat           radius,
	                    const gfloat    *impulse,
	                    gfloat           volume);
	gboolean (*hold)   (LrgLiquidField  *self,
	                    guint64          key,
	                    const LrgLiquidFloater *floater,
	                    gfloat          *out_force,
	                    gfloat          *out_torque);
	gboolean (*sample_for) (LrgLiquidField  *self,
	                        guint64          key,
	                        const gfloat    *point,
	                        LrgLiquidSample *out);

	/*< private >*/
	gpointer _reserved[4];
};

/**
 * lrg_liquid_field_sample:
 * @self: an #LrgLiquidField
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates): the liquid there
 *
 * The liquid at a point, or below or above it on the same storey.  Call it
 * from the thread that changes the field.
 *
 * Returns: %FALSE where there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_field_sample (LrgLiquidField  *self,
                                  const gfloat    *point,
                                  LrgLiquidSample *out);

/**
 * lrg_liquid_field_push:
 * @self: an #LrgLiquidField
 * @point: (array fixed-size=3): where
 * @radius: over how wide a circle, in metres
 * @impulse: (array fixed-size=3): N s given to the liquid
 * @volume: m3 a body has taken from the liquid there since the last call,
 *   negative when it leaves
 *
 * What a body does to the liquid.  Fields that cannot move ignore it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_field_push (LrgLiquidField *self,
                            const gfloat   *point,
                            gfloat          radius,
                            const gfloat   *impulse,
                            gfloat          volume);

/**
 * lrg_liquid_field_hold:
 * @self: an #LrgLiquidField
 * @key: which body, the same number every time
 * @floater: (nullable): how it lies in the liquid, %NULL when it has left
 * @out_force: (out caller-allocates) (array fixed-size=3): N on the body from the
 *   waves that it and others have made
 * @out_torque: (out caller-allocates) (array fixed-size=3): N m about the middle of
 *   @floater
 *
 * Where a body is in the liquid, told before each step.  A field that computes
 * the waves of what moves in it presses the surface down there and says how the
 * waves answer; others ignore it.  The volume is what
 * lrg_liquid_field_sample_for() gives for the body.
 *
 * Returns: %TRUE when the liquid makes the body's waves itself; nobody has to
 *   estimate then what they take from it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_field_hold (LrgLiquidField         *self,
                                guint64                 key,
                                const LrgLiquidFloater *floater,
                                gfloat                 *out_force,
                                gfloat                 *out_torque);

/**
 * lrg_liquid_field_sample_for:
 * @self: an #LrgLiquidField
 * @key: which body asks (lrg_liquid_field_hold())
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates): the liquid there
 *
 * Like lrg_liquid_field_sample(), without the waves that
 * lrg_liquid_field_hold() answers the body with.
 *
 * Returns: %FALSE where there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_field_sample_for (LrgLiquidField  *self,
                                      guint64          key,
                                      const gfloat    *point,
                                      LrgLiquidSample *out);

#define LRG_TYPE_LIQUID_BASIN (lrg_liquid_basin_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidBasin, lrg_liquid_basin, LRG, LIQUID_BASIN, GObject)

/**
 * lrg_liquid_basin_new:
 * @liquid: (nullable): what is in it, %NULL for water
 * @min: (array fixed-size=3): smallest corner in the world
 * @max: (array fixed-size=3): largest corner; its y is the surface
 *
 * A box of still liquid.
 *
 * Returns: (transfer full): a new #LrgLiquidBasin
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidBasin * lrg_liquid_basin_new (const LrgLiquid *liquid,
                                       const gfloat    *min,
                                       const gfloat    *max);

/**
 * lrg_liquid_basin_new_from_water:
 * @liquid: (nullable): what is in it, %NULL for water
 * @water: the drawn water
 * @depth: metres from its level to the ground
 *
 * The liquid an #LrgWaterComponent shows: its outline, level and waves, which
 * carry what floats up and down.  The basin keeps no reference: it is empty
 * once @water is gone.
 *
 * Returns: (transfer full): a new #LrgLiquidBasin
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidBasin * lrg_liquid_basin_new_from_water (const LrgLiquid   *liquid,
                                                  LrgWaterComponent *water,
                                                  gfloat             depth);

/**
 * lrg_liquid_basin_set_current:
 * @self: an #LrgLiquidBasin
 * @velocity: (array fixed-size=3): m/s everywhere in it
 *
 * Makes it flow.  In a river of an #LrgWaterBody the length of @velocity is
 * the speed and the river gives the direction.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_basin_set_current (LrgLiquidBasin *self,
                                   const gfloat   *velocity);

/**
 * lrg_liquid_basin_set_closed:
 * @self: a box from lrg_liquid_basin_new()
 * @closed: whether its walls hold the liquid; not at first, as in a lake
 * @rim: height of the lowest of them, world y; %G_MAXFLOAT for one nothing runs
 *   over
 *
 * What goes into a closed basin raises it by the volume it takes, and what
 * leaves lets it back.  Liquid over @rim is gone, and the basin is lower by that
 * when things are taken out again.  #LrgBuoyancy tells the basin what is in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_basin_set_closed (LrgLiquidBasin *self,
                                  gboolean        closed,
                                  gfloat          rim);

/**
 * lrg_liquid_basin_get_overflow:
 * @self: an #LrgLiquidBasin
 *
 * Returns: m3 that have run over the rim of a closed one
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_basin_get_overflow (LrgLiquidBasin *self);

/**
 * lrg_liquid_basin_get_liquid:
 * @self: an #LrgLiquidBasin
 *
 * Returns: (transfer none): what is in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquid * lrg_liquid_basin_get_liquid (LrgLiquidBasin *self);

G_END_DECLS
