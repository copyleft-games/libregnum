/* lrg-air-responses.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirResponses: what a place does to sound, kept.  LrgAirWave works out the
 * low part of the response between places, one run from a listener giving all
 * places at once; what is above follows from it.  Baked for a level and saved
 * beside it, or made while a game runs, around the listener.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-gpu-compute.h"
#include "lrg-air-grid.h"
#include "lrg-air-wave.h"
#include "lrg-air-paths.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_RESPONSES (lrg_air_responses_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirResponses, lrg_air_responses, LRG, AIR_RESPONSES, GObject)

/**
 * LrgAirBakeProgress:
 * @done: runs that are done
 * @total: runs in all
 * @user_data: what was given with the function
 *
 * Told after each run of lrg_air_responses_bake().
 *
 * Returns: %FALSE to stop; what is done so far is kept
 *
 * Since: 0.34
 */
typedef gboolean (*LrgAirBakeProgress) (guint    done,
                                        guint    total,
                                        gpointer user_data);

/**
 * lrg_air_responses_new:
 *
 * Creates an empty store.  All its functions may be called from any thread.
 *
 * Returns: (transfer full): a new #LrgAirResponses
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirResponses * lrg_air_responses_new (void);

/**
 * lrg_air_responses_add_place:
 * @self: an #LrgAirResponses
 * @point: (array fixed-size=3): a point in open space
 *
 * Adds a place responses are kept for.  Places are both where sound comes from
 * and where it is heard.
 *
 * Returns: its number, %G_MAXUINT for a point that is not finite
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_responses_add_place (LrgAirResponses *self,
                                   const gfloat    *point);

/**
 * lrg_air_responses_add_places:
 * @self: an #LrgAirResponses
 * @snapshot: the level
 * @center: (array fixed-size=3) (nullable): only near this point, %NULL for
 *   the whole level
 * @radius: how near, in metres
 * @spacing: metres between places in a room, 0 for 2.5
 *
 * Adds a sensible set of places: in each room, at the height of a head above
 * its floor, @spacing apart and at least one; on both sides of each opening;
 * and outside near the openings only.  Where there is a place already none is
 * added.
 *
 * Returns: how many were added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_responses_add_places (LrgAirResponses *self,
                                    LrgAirSnapshot  *snapshot,
                                    const gfloat    *center,
                                    gfloat           radius,
                                    gfloat           spacing);

/**
 * lrg_air_responses_get_n_places:
 * @self: an #LrgAirResponses
 *
 * Returns: how many places there are
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_responses_get_n_places (LrgAirResponses *self);

/**
 * lrg_air_responses_get_place:
 * @self: an #LrgAirResponses
 * @place: the number of a place
 * @out: (out caller-allocates) (array fixed-size=3): where it is
 *
 * Where a place is.
 *
 * Returns: %FALSE when there is none with that number
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_responses_get_place (LrgAirResponses *self,
                                      guint            place,
                                      gfloat          *out);

/**
 * lrg_air_responses_get_n_pairs:
 * @self: an #LrgAirResponses
 *
 * Returns: how many responses it keeps, each good both ways
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_responses_get_n_pairs (LrgAirResponses *self);

/**
 * lrg_air_responses_get_memory:
 * @self: an #LrgAirResponses
 *
 * Returns: the bytes the responses take, about one for each sample
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_air_responses_get_memory (LrgAirResponses *self);

/**
 * lrg_air_responses_set_live_memory:
 * @self: an #LrgAirResponses
 * @bytes: how much, 64 MiB at first
 *
 * How much of what an #LrgAirSound works out while it plays is kept.  Above
 * that what is furthest away is forgotten, and made again when it is needed.  What was baked, measured or loaded always stays.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_responses_set_live_memory (LrgAirResponses *self,
                                        gsize            bytes);

/**
 * lrg_air_responses_measure:
 * @self: an #LrgAirResponses
 * @snapshot: the level
 * @level: the level of the grid whose cells the waves use
 * @place: the place to run from
 * @seconds: length of the responses
 * @reach: metres around the place that are worked on, 0 for the whole grid
 * @backend: where it runs
 * @compute: (nullable): the graphics card, %NULL to look for the window's
 * @error: return location for a #GError
 *
 * Runs the waves once from a place and keeps the responses to the other
 * places within @reach (the nearest %LRG_AIR_WAVE_MAX_POINTS).  They belong
 * to the doors and holes there are now: another set is kept beside them when
 * those change.
 *
 * Returns: %FALSE when the place is not in open space, or the backend is not
 *   there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_responses_measure (LrgAirResponses  *self,
                                    LrgAirSnapshot   *snapshot,
                                    guint             level,
                                    guint             place,
                                    gfloat            seconds,
                                    gfloat            reach,
                                    LrgAirBackend     backend,
                                    LrgGpuCompute    *compute,
                                    GError          **error);

/**
 * lrg_air_responses_is_known:
 * @self: an #LrgAirResponses
 * @snapshot: the level as it is now
 * @place: a place
 * @cell: cells of the waves in metres
 *
 * Whether there was a run from @place with cells of @cell or finer, with the
 * doors as they are now.
 *
 * Returns: %TRUE when nothing is to be done
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_responses_is_known (LrgAirResponses *self,
                                     LrgAirSnapshot  *snapshot,
                                     guint            place,
                                     gfloat           cell);

/**
 * lrg_air_responses_bake:
 * @self: an #LrgAirResponses with places
 * @snapshot: the level
 * @level: the level of the grid whose cells the waves use: cells of 6.25 cm
 *   carry waves to 900 Hz, 12.5 cm to 450
 * @seconds: length of the responses; what is longer goes on as its room
 *   decays
 * @reach: metres around each place, 0 for the whole grid
 * @backend: where it runs
 * @compute: (nullable): the graphics card
 * @progress: (nullable) (scope call): told after each run
 * @user_data: for @progress
 * @error: return location for a #GError
 *
 * Runs the waves from every place that is not known yet, so a bake that was
 * stopped goes on where it was.
 *
 * Returns: %FALSE when it was stopped or failed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_responses_bake (LrgAirResponses     *self,
                                 LrgAirSnapshot      *snapshot,
                                 guint                level,
                                 gfloat               seconds,
                                 gfloat               reach,
                                 LrgAirBackend        backend,
                                 LrgGpuCompute       *compute,
                                 LrgAirBakeProgress   progress,
                                 gpointer             user_data,
                                 GError             **error);

/**
 * lrg_air_responses_save:
 * @self: an #LrgAirResponses
 * @path: (type filename): a file, by custom `LEVEL.rair` beside the level
 * @error: return location for a #GError
 *
 * Writes places and responses to a file.
 *
 * Returns: whether it worked
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_responses_save (LrgAirResponses  *self,
                                 const gchar      *path,
                                 GError          **error);

/**
 * lrg_air_responses_load:
 * @path: (type filename): a file of lrg_air_responses_save()
 * @error: return location for a #GError
 *
 * Reads places and responses.  A damaged file is an error, never a crash.
 *
 * Returns: (transfer full) (nullable): the store
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirResponses * lrg_air_responses_load (const gchar  *path,
                                          GError      **error);

/**
 * lrg_air_responses_make_response:
 * @self: (nullable): an #LrgAirResponses, %NULL for the paths alone
 * @paths: the level, with its listener set
 * @source: (array fixed-size=3): where the sound is
 * @rate: samples a second
 * @seconds: length
 * @out_n: (out): samples in the result
 * @out_top: (out) (optional): up to which frequency it comes from waves, 0
 *   when nothing near is known
 *
 * The whole response from @source to the listener as an ear without a head
 * hears it: a click of 1 Pa at 1 m, convolve a sound in pascal at 1 m with it.
 * Direct sound and echoes in sight are exact; the waves of the nearest places
 * give what is below @out_top; what is above follows the envelope of the
 * waves, less what walls, air and corners take from each octave more than
 * there.
 *
 * Returns: (transfer full) (array length=out_n): the samples
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_air_responses_make_response (LrgAirResponses *self,
                                          LrgAirPaths     *paths,
                                          const gfloat    *source,
                                          guint            rate,
                                          gfloat           seconds,
                                          guint           *out_n,
                                          gfloat          *out_top);

G_END_DECLS
