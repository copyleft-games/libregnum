/* lrg-air-paths.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPaths: how sound gets from one place to another, worked out in
 * microseconds from the shapes of the shared grid: the shortest way through
 * doors and round corners, what each bend takes in each octave, echoes from
 * walls in sight, what comes through closed walls by their mass, and how
 * joined rooms fill with sound and lose it again.  It knows no waves; it is
 * the answer until LrgAirResponses has a better one, and it says how what is
 * above the waves differs from them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-material.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

/**
 * lrg_air_attenuation:
 * @frequency: in Hz
 * @kelvin: temperature of the air
 * @humidity: relative humidity, 0 .. 1
 * @pressure: of the air, in pascal
 *
 * What still air takes from sound that passes, by ISO 9613-1.
 *
 * Returns: decibels a metre
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_attenuation (gfloat frequency,
                            gfloat kelvin,
                            gfloat humidity,
                            gfloat pressure);

/**
 * lrg_air_bend_loss:
 * @detour: how much longer the way round the edge is than the straight line,
 *   in metres
 * @wavelength: in metres
 *
 * What an edge takes from sound that bends round it, by the formula of Kurze
 * and Anderson (1971) for Maekawa's measurements: 5 dB for a way that only
 * just touches the edge, 10 dB more or so for each ten times the detour, 24
 * dB at most.
 *
 * Returns: decibels
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_bend_loss (gfloat detour,
                          gfloat wavelength);

/**
 * lrg_air_snapshot_get_wall_loss:
 * @self: an #LrgAirSnapshot
 * @from: (array fixed-size=3): a point in open space
 * @to: (array fixed-size=3): another
 * @out_loss: (out caller-allocates) (array fixed-size=8): decibels lost in
 *   each octave band, beyond the distance
 *
 * What the walls on the straight line between two points take, each by the
 * mass of its material (lrg_air_material_get_transmission()).
 *
 * Returns: the number of walls in the way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_snapshot_get_wall_loss (LrgAirSnapshot *self,
                                      const gfloat   *from,
                                      const gfloat   *to,
                                      gfloat         *out_loss);

typedef struct _LrgAirPath LrgAirPath;
typedef struct _LrgAirEcho LrgAirEcho;

/**
 * LrgAirPath:
 * @length: metres along the way; 0 when there is none through the air
 * @in_sight: whether it is the straight line
 * @n_bends: how many corners it goes round
 * @toward: (array fixed-size=3): at the listener, the direction the sound
 *   comes from: the door, not the wall
 * @away: (array fixed-size=3): at the source, the direction it leaves in
 * @loss: (array fixed-size=8): decibels the bends and the air take in each
 *   octave band, beyond 1 / @length
 *
 * The shortest way of sound from a source to the listener.
 *
 * Since: 0.36
 */
struct _LrgAirPath
{
	gfloat   length;
	gboolean in_sight;
	guint    n_bends;
	gfloat   toward[3];
	gfloat   away[3];
	gfloat   loss[LRG_AIR_N_BANDS];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_path_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_PATH (lrg_air_path_get_type ())

/**
 * lrg_air_path_copy:
 * @path: (nullable): an #LrgAirPath
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_path_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPath * lrg_air_path_copy (const LrgAirPath *path);

/**
 * lrg_air_path_free:
 * @path: (transfer full) (nullable): an #LrgAirPath
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_path_free (LrgAirPath *path);

/**
 * LrgAirEcho:
 * @length: metres from the source to the wall and on to the listener
 * @toward: (array fixed-size=3): at the listener, the direction it comes from
 * @away: (array fixed-size=3): at the source, the direction it leaves in
 * @loss: (array fixed-size=8): decibels the wall and the air take in each
 *   octave band, beyond 1 / @length
 *
 * One echo from a flat wall that both the source and the listener see.
 *
 * Since: 0.36
 */
struct _LrgAirEcho
{
	gfloat length;
	gfloat toward[3];
	gfloat away[3];
	gfloat loss[LRG_AIR_N_BANDS];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_echo_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_ECHO (lrg_air_echo_get_type ())

/**
 * lrg_air_echo_copy:
 * @echo: (nullable): an #LrgAirEcho
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_echo_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirEcho * lrg_air_echo_copy (const LrgAirEcho *echo);

/**
 * lrg_air_echo_free:
 * @echo: (transfer full) (nullable): an #LrgAirEcho
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_echo_free (LrgAirEcho *echo);

#define LRG_TYPE_AIR_PATHS (lrg_air_paths_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirPaths, lrg_air_paths, LRG, AIR_PATHS, GObject)

/**
 * lrg_air_paths_new:
 * @snapshot: the place
 *
 * Gets a place ready: what each pair of rooms hears through the wall between
 * them.  One thread at a time may use the object.
 *
 * Returns: (transfer full): a new #LrgAirPaths
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirPaths * lrg_air_paths_new (LrgAirSnapshot *snapshot);

/**
 * lrg_air_paths_get_snapshot:
 * @self: an #LrgAirPaths
 *
 * Returns: (transfer none): the place
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSnapshot * lrg_air_paths_get_snapshot (LrgAirPaths *self);

/**
 * lrg_air_paths_set_air:
 * @self: an #LrgAirPaths
 * @kelvin: temperature
 * @humidity: relative humidity, 0 .. 1
 * @pressure: in pascal
 *
 * The state of the air: 293.15 K, 0.5 and 101325 Pa at first.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_paths_set_air (LrgAirPaths *self,
                            gfloat       kelvin,
                            gfloat       humidity,
                            gfloat       pressure);

/**
 * lrg_air_paths_set_listener:
 * @self: an #LrgAirPaths
 * @point: (array fixed-size=3): where it listens
 * @reach: how far a way may be, in metres
 *
 * Moves the listener.  Ways are looked for on a lattice of a quarter of a
 * metre or so, when they are asked for: to places inside the same building or
 * some 15 m around in the open all at once, to those further off one by one,
 * which takes some milliseconds each and is remembered.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_paths_set_listener (LrgAirPaths  *self,
                                 const gfloat *point,
                                 gfloat        reach);

/**
 * lrg_air_paths_find:
 * @self: an #LrgAirPaths
 * @source: (array fixed-size=3): where the sound is
 * @out: (out caller-allocates): the way
 *
 * The shortest way from a source to the listener, pulled tight round the
 * corners.
 *
 * Returns: %FALSE when there is none: a closed room, or too far
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_paths_find (LrgAirPaths  *self,
                             const gfloat *source,
                             LrgAirPath   *out);

/**
 * lrg_air_paths_get_way:
 * @self: an #LrgAirPaths
 * @source: (array fixed-size=3): where the sound is
 * @out_n: (out): floats in the result, three a point
 *
 * The way lrg_air_paths_find() found, to draw it: the source, each corner and the
 * listener.
 *
 * Returns: (transfer full) (nullable) (array length=out_n): the points, %NULL
 *   when there is no way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_air_paths_get_way (LrgAirPaths  *self,
                                const gfloat *source,
                                guint        *out_n);

/**
 * lrg_air_paths_find_echoes:
 * @self: an #LrgAirPaths
 * @source: (array fixed-size=3): where the sound is
 * @out: (out caller-allocates) (array length=max): the echoes, loudest first
 * @max: room in @out
 *
 * The echoes of the flat surfaces around the two, by mirroring the source.
 *
 * Returns: how many there are
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_paths_find_echoes (LrgAirPaths  *self,
                                 const gfloat *source,
                                 LrgAirEcho   *out,
                                 guint         max);

/**
 * lrg_air_paths_get_decay:
 * @self: an #LrgAirPaths
 * @source: (array fixed-size=3): where the sound is
 * @through_walls: whether sound also passes closed walls
 * @bin: seconds of a bin
 * @n_bins: bins in each band
 * @out: (out caller-allocates) (array): 8 x @n_bins values, one band after
 *   the other
 *
 * What the rooms make of a click at @source that is 1 Pa s at 1 m: each room
 * fills through its openings and loses to its walls and the air, by the
 * energy balance of joined rooms (Cremer and Mueller) with Eyring's
 * absorption, and an opening also shines into the next room.  The value is
 * the energy density of the response, |H|^2 a second, from the first arrival
 * on; the first arrival itself and echoes in sight are not in it apart.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_paths_get_decay (LrgAirPaths  *self,
                              const gfloat *source,
                              gboolean      through_walls,
                              gfloat        bin,
                              guint         n_bins,
                              gfloat       *out);

G_END_DECLS
