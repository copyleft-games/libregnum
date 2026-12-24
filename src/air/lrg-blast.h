/* lrg-blast.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blast waves of explosions from published data, and what they do to bodies,
 * panes and ears.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "../destruction/lrg-destruction-world.h"
#include "lrg-air-grid.h"
#include "lrg-air-sound.h"

G_BEGIN_DECLS

/**
 * LrgBlastBurst:
 * @LRG_BLAST_BURST_GROUND: a charge on the ground: a half sphere, which the
 *   data were measured with
 * @LRG_BLAST_BURST_AIR: a charge in the air, far from everything: as one of
 *   1 / 1.8 of the mass on the ground
 *
 * Where a charge goes off.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_BLAST_BURST_GROUND,
	LRG_BLAST_BURST_AIR
} LrgBlastBurst;

LRG_AVAILABLE_IN_ALL
GType lrg_blast_burst_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLAST_BURST (lrg_blast_burst_get_type ())

/**
 * LrgBlastWave:
 * @distance: from the charge in m; round corners, along the way
 * @scaled: @distance / mass^(1/3) in m/kg^(1/3)
 * @arrival: of the front after the explosion, in s
 * @peak: overpressure of the front in Pa
 * @duration: until the pressure is back at that of the air, in s
 * @impulse: of that part, in Pa s
 * @decay: how fast it falls: p = peak (1 - t / T) exp (-decay t / T)
 * @reflected: overpressure on a wall it meets head on, in Pa
 * @reflected_impulse: impulse on that wall, in Pa s
 * @negative: how far it falls below afterwards, in Pa
 * @negative_duration: for how long, in s
 * @speed: of the front in m/s
 * @valid: whether everything is within the measured range; outside it is
 *   the nearest edge carried on
 *
 * One blast wave at one place.
 *
 * Since: 0.34
 */
typedef struct
{
	gdouble  distance;
	gdouble  scaled;
	gdouble  arrival;
	gdouble  peak;
	gdouble  duration;
	gdouble  impulse;
	gdouble  decay;
	gdouble  reflected;
	gdouble  reflected_impulse;
	gdouble  negative;
	gdouble  negative_duration;
	gdouble  speed;
	gboolean valid;
} LrgBlastWave;

LRG_AVAILABLE_IN_ALL
GType lrg_blast_wave_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BLAST_WAVE (lrg_blast_wave_get_type ())

/**
 * lrg_blast_wave_copy:
 * @self: an #LrgBlastWave
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBlastWave * lrg_blast_wave_copy (const LrgBlastWave *self);

/**
 * lrg_blast_wave_free:
 * @self: (nullable): an #LrgBlastWave
 *
 * Frees a copy.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_blast_wave_free (LrgBlastWave *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBlastWave, lrg_blast_wave_free)

/**
 * lrg_blast_wave_init:
 * @self: (out caller-allocates): the wave
 * @mass: kg of TNT, or what is worth as much (lrg_blast_get_equivalence())
 * @distance: in m
 * @burst: where it goes off
 *
 * The wave of one charge in the open: Kingery and Bulmash's compilation of
 * measurements in Swisdak's form (1994), from 0.2 to 40 m/kg^(1/3); pressure
 * to 198.5 and impulse to 158.7.
 *
 * Returns: whether that is within the data (@valid)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blast_wave_init (LrgBlastWave  *self,
                              gdouble        mass,
                              gdouble        distance,
                              LrgBlastBurst  burst);

/**
 * lrg_blast_wave_get_pressure:
 * @self: an #LrgBlastWave
 * @time: seconds after the front
 *
 * Friedlander's curve while the pressure is above that of the air, and
 * Granstrom's cubic below.
 *
 * Returns: overpressure in Pa
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_wave_get_pressure (const LrgBlastWave *self,
                                     gdouble             time);

/**
 * lrg_blast_wave_get_impulse_on:
 * @self: an #LrgBlastWave
 * @width: of the face it meets, in m
 * @height: of that face, in m
 * @depth: of the body behind it, in m
 * @fixed: %TRUE for a wall, which nothing gets round
 *
 * The push on a block: the reflected pressure on the front, relieved from
 * the edges within 3 S / U, then pressure and wind against it, less the
 * pressure that gets behind it (the loading of a closed block in US manuals
 * from TM 5-1300 to UFC 3-340-02, simplified).
 *
 * Returns: momentum in N s
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_wave_get_impulse_on (const LrgBlastWave *self,
                                       gdouble             width,
                                       gdouble             height,
                                       gdouble             depth,
                                       gboolean            fixed);

/**
 * lrg_blast_get_equivalence:
 * @explosive: "tnt", "c4", "petn", "comp-b", "anfo" or "black-powder"
 *
 * Returns: kg of TNT with the same peak pressure as 1 kg of it; 1 for a name
 *   that is none of these
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_get_equivalence (const gchar *explosive);

/**
 * lrg_blast_get_window_probability:
 * @peak: overpressure in Pa
 * @area: of the pane in m2
 *
 * How likely a window breaks: the curves of the US Department of Defense
 * (DDESB TP 20, 2018) for panes of 0.37, 0.98 and 1.625 m2 of ordinary glass
 * 2.2 to 5.6 mm thick; between them by area.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_get_window_probability (gdouble peak,
                                          gdouble area);

/**
 * LrgBlastEffect:
 * @name: a short name, "eardrum-1"
 * @peak: overpressure in Pa
 * @text: what it means and who says so
 *
 * One published threshold.  Data only: nothing in the engine acts on it.
 *
 * Since: 0.34
 */
typedef struct
{
	const gchar *name;
	gdouble      peak;
	const gchar *text;
} LrgBlastEffect;

/**
 * lrg_blast_list_effects: (skip)
 * @out_n: (out): how many
 *
 * Thresholds of hearing, injury and damage by peak overpressure, lowest
 * first.
 *
 * Returns: (transfer none) (array length=out_n): the table
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgBlastEffect * lrg_blast_list_effects (guint *out_n);

/**
 * lrg_blast_get_effect_pressure:
 * @name: a name of lrg_blast_list_effects()
 *
 * Returns: its overpressure in Pa, 0 for a name that is none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_get_effect_pressure (const gchar *name);

#define LRG_TYPE_BLAST_FIELD (lrg_blast_field_get_type ())

/**
 * LrgBlastField:
 *
 * One or more charges in a place.  With an #LrgAirSnapshot walls shield from
 * them, waves come through openings and round corners, bounce off walls, and
 * a closed room keeps its pressure up.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBlastField, lrg_blast_field, LRG, BLAST_FIELD, GObject)

/**
 * lrg_blast_field_new:
 * @snapshot: (nullable): the place, or %NULL for open ground
 *
 * Returns: (transfer full): a field without charges
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBlastField * lrg_blast_field_new (LrgAirSnapshot *snapshot);

/**
 * lrg_blast_field_add_charge:
 * @self: an #LrgBlastField
 * @position: (array fixed-size=3): where
 * @mass: kg of TNT
 * @burst: on the ground or in the air
 * @time: when, in s
 *
 * Adds a charge.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_blast_field_add_charge (LrgBlastField *self,
                                 const gfloat  *position,
                                 gdouble        mass,
                                 LrgBlastBurst  burst,
                                 gdouble        time);

/**
 * lrg_blast_field_get_waves:
 * @self: an #LrgBlastField
 * @point: (array fixed-size=3): a place
 *
 * The waves that pass there, each with its arrival on the field's clock:
 * straight, or the shortest way round; and one bounce off each wall around.
 *
 * Returns: (transfer full) (element-type LrgBlastWave): the waves, first to
 *   arrive first
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_blast_field_get_waves (LrgBlastField *self,
                                       const gfloat  *point);

/**
 * lrg_blast_field_get_pressure:
 * @self: an #LrgBlastField
 * @point: (array fixed-size=3): a place
 * @time: when, in s
 *
 * All waves there added up, and what stays in a closed room.  Adding is
 * right for weak waves; two strong ones make somewhat more.
 *
 * Returns: overpressure in Pa
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_field_get_pressure (LrgBlastField *self,
                                      const gfloat  *point,
                                      gdouble        time);

/**
 * lrg_blast_field_get_room_pressure:
 * @self: an #LrgBlastField
 * @point: (array fixed-size=3): a place
 *
 * What the hot gas of the charges adds to the room of @point for as long as
 * it cannot leave: 2.25 MPa (mass / volume)^0.72 (Weibull, 1968), up to 5 kg
 * in a cubic metre.
 *
 * Returns: overpressure in Pa, 0 outdoors
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_blast_field_get_room_pressure (LrgBlastField *self,
                                           const gfloat  *point);

/**
 * lrg_blast_field_push_bodies:
 * @self: an #LrgBlastField
 * @world: the bodies
 *
 * Pushes every dynamic body with lrg_blast_wave_get_impulse_on() of its
 * bounding box, away from the charge, or from the opening or corner the wave
 * came round last.  The pushes are given at once, as if all waves were there;
 * lrg_blast_field_advance() gives each when it arrives.
 *
 * Returns: how many bodies were pushed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_blast_field_push_bodies (LrgBlastField    *self,
                                   LrgDynamicsWorld *world);

/**
 * lrg_blast_field_damage:
 * @self: an #LrgBlastField
 * @world: the destructibles
 * @energy_scale: joules of damage for each joule of blast energy that meets
 *   a destructible; 1 is physical, games like more
 * @seed: which panes break when that is a matter of luck
 *
 * Queues damage on every destructible the waves reach, by what arrives
 * there: glass breaks as lrg_blast_get_window_probability() says; everything
 * else gets the energy the wave carries through its face.
 *
 * Returns: how many destructibles were hit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_blast_field_damage (LrgBlastField       *self,
                              LrgDestructionWorld *world,
                              gdouble              energy_scale,
                              guint64              seed);

/**
 * lrg_blast_field_advance:
 * @self: an #LrgBlastField
 * @bodies: (nullable): the bodies to push
 * @things: (nullable): the destructibles to damage
 * @until: the end of the step, on the clock of the charges
 * @energy_scale: as in lrg_blast_field_damage()
 * @seed: as in lrg_blast_field_damage(), the same at each call
 *
 * Lets the waves run on: what they have reached before @until is pushed and
 * damaged, each once for each charge.  Call it at each fixed step until it
 * returns %FALSE.
 *
 * Returns: whether waves are still under way
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blast_field_advance (LrgBlastField       *self,
                                  LrgDynamicsWorld    *bodies,
                                  LrgDestructionWorld *things,
                                  gdouble              until,
                                  gdouble              energy_scale,
                                  guint64              seed);

/**
 * lrg_blast_field_ignore_body:
 * @self: an #LrgBlastField
 * @body: a body not to push, such as the shell of the charge; %G_MAXUINT for
 *   none
 *
 * Leaves out one body.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_blast_field_ignore_body (LrgBlastField *self,
                                  guint          body);

/**
 * lrg_blast_field_make_sounds:
 * @self: an #LrgBlastField
 * @point: (array fixed-size=3): the listener
 *
 * Each charge's first wave there as a sound at the charge, 1 m from which it
 * has the pressure that spreads as 1/r to what the data give at @point.  The
 * walls are left to whatever carries the sound.
 *
 * Returns: (transfer full) (element-type LrgAirSound): one sound a charge
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_blast_field_make_sounds (LrgBlastField *self,
                                         const gfloat  *point);

G_END_DECLS
