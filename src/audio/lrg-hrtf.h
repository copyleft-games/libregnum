/* lrg-hrtf.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A head as it was measured: what a sound from each direction becomes at the
 * left and at the right ear.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

#define LRG_TYPE_HRTF  (lrg_hrtf_get_type ())
#define LRG_HRTF_ERROR (lrg_hrtf_error_quark ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHrtf, lrg_hrtf, LRG, HRTF, GObject)

/**
 * LrgHrtfError:
 * @LRG_HRTF_ERROR_NOT_FOUND: there is no head of that name
 * @LRG_HRTF_ERROR_DAMAGED: the file is cut off, or not what was written
 * @LRG_HRTF_ERROR_UNSUPPORTED: a version, or a kind of measurement, that is not read
 * @LRG_HRTF_ERROR_INVALID: the measurements make no head: too few directions,
 *   values that are no numbers, silence
 *
 * Why there is no head.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_HRTF_ERROR_NOT_FOUND,
	LRG_HRTF_ERROR_DAMAGED,
	LRG_HRTF_ERROR_UNSUPPORTED,
	LRG_HRTF_ERROR_INVALID
} LrgHrtfError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_hrtf_error_quark (void);

/**
 * LRG_HRTF_RATE:
 *
 * Samples a second of the heads that come with the engine.
 *
 * Since: 0.41
 */
#define LRG_HRTF_RATE (48000u)

/**
 * LRG_HRTF_TAPS:
 *
 * Samples of a response, unless something else is asked for.
 *
 * Since: 0.41
 */
#define LRG_HRTF_TAPS (128u)

/**
 * LRG_HRTF_MOST_TAPS:
 *
 * The longest response a head may have.
 *
 * Since: 0.41
 */
#define LRG_HRTF_MOST_TAPS (512u)

/**
 * lrg_hrtf_new_from_file:
 * @path: a `.rhrtf` file, or a SOFA file (`.sofa`, AES69)
 * @error: (nullable): return location for an error
 *
 * Reads a head.  What kind of file it is is seen from what is in it.  A SOFA
 * file is turned into a head as by lrg_hrtf_new_from_measurements(), which
 * takes about a second: do it once, and lrg_hrtf_save() the result.
 *
 * This reads a file and reckons; call it on a thread when something else is
 * waiting.
 *
 * Returns: (transfer full) (nullable): the head, or %NULL
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_hrtf_new_from_file (const gchar  *path,
                                  GError      **error);

/**
 * lrg_hrtf_new_from_bytes:
 * @bytes: what is in a `.rhrtf` or a SOFA file
 * @error: (nullable): return location for an error
 *
 * As lrg_hrtf_new_from_file(), for a file that was read already.
 *
 * Returns: (transfer full) (nullable): the head, or %NULL
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_hrtf_new_from_bytes (GBytes  *bytes,
                                   GError **error);

/**
 * lrg_hrtf_new_named:
 * @name: a head, such as "ku100"
 * @error: (nullable): return location for an error
 *
 * Reads a head by its name: `NAME.rhrtf` in one of the folders of
 * `LRG_HRTF_PATH`, in `libregnum/hrtf` of the user's and the system's data
 * folders, or where the engine was installed.
 *
 * Returns: (transfer full) (nullable): the head, or %NULL
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_hrtf_new_named (const gchar  *name,
                              GError      **error);

/**
 * lrg_hrtf_list_names:
 *
 * All heads that lrg_hrtf_new_named() finds, sorted.
 *
 * Returns: (transfer full): names
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_hrtf_list_names (void);

/**
 * lrg_hrtf_new_from_measurements:
 * @name: how it is called
 * @rate: samples a second of @responses
 * @n_directions: from how many directions it was measured, 16 at least
 * @directions: (array): three numbers for each: right, up and back, of any
 *   length but 0
 * @n_samples: samples of one response, 16 to 16384
 * @responses: (array): `n_directions x 2 x n_samples` values, the left ear first
 * @delays: (array) (nullable): `n_directions x 2` samples by which the
 *   responses are late in addition, or %NULL
 * @n_taps: how long the responses of the head are to be, 32 to
 *   %LRG_HRTF_MOST_TAPS
 * @error: (nullable): return location for an error
 *
 * Makes a head of impulse responses that were measured or reckoned.
 *
 * The directions may lie anyhow.  The head has its responses on an even grid of
 * 812 directions; between the measured ones they are fitted by a plane through
 * the nearest.  Each is kept as minimum phase and a delay, so that two
 * neighbours can be mixed without cancelling each other.  What all directions
 * have in common (the microphone, the loudspeaker, the ear canal) is taken out:
 * sound from everywhere at once keeps its colour.
 *
 * Returns: (transfer full) (nullable): the head, with %LRG_HRTF_RATE samples a
 *   second, or %NULL
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_hrtf_new_from_measurements (const gchar   *name,
                                          gdouble        rate,
                                          guint          n_directions,
                                          const gfloat  *directions,
                                          guint          n_samples,
                                          const gfloat  *responses,
                                          const gfloat  *delays,
                                          guint          n_taps,
                                          GError       **error);

/**
 * lrg_hrtf_to_bytes:
 * @self: an #LrgHrtf
 *
 * What a `.rhrtf` file of this head holds.  Responses are kept with 16 bits.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_hrtf_to_bytes (LrgHrtf *self);

/**
 * lrg_hrtf_save:
 * @self: an #LrgHrtf
 * @path: where to
 * @error: (nullable): return location for an error
 *
 * Writes a `.rhrtf` file.
 *
 * Returns: whether it was written
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hrtf_save (LrgHrtf      *self,
                        const gchar  *path,
                        GError      **error);

/**
 * lrg_hrtf_resampled:
 * @self: an #LrgHrtf
 * @rate: samples a second, 8000 to 192000
 *
 * The same head for sound of another rate.
 *
 * Returns: (transfer full): a head; @self itself when it has that rate
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_hrtf_resampled (LrgHrtf *self,
                              guint    rate);

/**
 * lrg_hrtf_get_name:
 * @self: an #LrgHrtf
 *
 * Returns: (transfer none): how it is called
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_hrtf_get_name (LrgHrtf *self);

/**
 * lrg_hrtf_set_name:
 * @self: an #LrgHrtf
 * @name: how it is to be called
 *
 * Gives a head another name.  lrg_hrtf_new_named() goes by the name of the file,
 * which should be the same.  Only for a head that nothing else uses yet.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hrtf_set_name (LrgHrtf     *self,
                        const gchar *name);

/**
 * lrg_hrtf_set_origin:
 * @self: an #LrgHrtf
 * @origin: (nullable): who measured it, and the license of the measurement
 *
 * Notes where a head is from.  It is saved with it.  Only for a head that
 * nothing else uses yet.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hrtf_set_origin (LrgHrtf     *self,
                          const gchar *origin);

/**
 * lrg_hrtf_get_origin:
 * @self: an #LrgHrtf
 *
 * Returns: (transfer none): who measured it, and the license; "" when nobody said
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_hrtf_get_origin (LrgHrtf *self);

/**
 * lrg_hrtf_get_rate:
 * @self: an #LrgHrtf
 *
 * Returns: samples a second
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_get_rate (LrgHrtf *self);

/**
 * lrg_hrtf_get_n_taps:
 * @self: an #LrgHrtf
 *
 * Returns: samples of one response
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_get_n_taps (LrgHrtf *self);

/**
 * lrg_hrtf_get_n_directions:
 * @self: an #LrgHrtf
 *
 * Returns: directions of the grid
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_get_n_directions (LrgHrtf *self);

/**
 * lrg_hrtf_get_direction:
 * @self: an #LrgHrtf
 * @index: which, below lrg_hrtf_get_n_directions()
 * @x: (out): to the right
 * @y: (out): up
 * @z: (out): back
 *
 * A direction of the grid, of length 1.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hrtf_get_direction (LrgHrtf *self,
                             guint    index,
                             gfloat  *x,
                             gfloat  *y,
                             gfloat  *z);

/**
 * lrg_hrtf_sample:
 * @self: an #LrgHrtf
 * @x: to the right of the head
 * @y: up from it
 * @z: behind it
 * @left: (out caller-allocates) (array) (nullable): lrg_hrtf_get_n_taps() samples
 *   for the left ear
 * @right: (out caller-allocates) (array) (nullable): the same for the right ear
 * @left_delay: (out) (nullable): samples by which the sound is at the left ear
 *   later than at the middle of the head; negative when it is earlier
 * @right_delay: (out) (nullable): the same for the right ear
 *
 * What a sound from a direction becomes at the ears.  Between the directions of
 * the grid the three around it are mixed; there is no jump anywhere on the
 * sphere.  The direction may have any length; for none at all it is the front.
 *
 * Neither allocates nor locks: this can be called on the audio thread.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hrtf_sample (LrgHrtf *self,
                      gfloat   x,
                      gfloat   y,
                      gfloat   z,
                      gfloat  *left,
                      gfloat  *right,
                      gfloat  *left_delay,
                      gfloat  *right_delay);

/**
 * lrg_hrtf_get_gain:
 * @self: an #LrgHrtf
 * @x: to the right of the head
 * @y: up from it
 * @z: behind it
 * @frequency: hertz
 * @left: (out) (nullable): decibels at the left ear
 * @right: (out) (nullable): decibels at the right ear
 *
 * How loud a tone from a direction is at the ears; 0 is what it is on the
 * average of all directions.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hrtf_get_gain (LrgHrtf *self,
                        gfloat   x,
                        gfloat   y,
                        gfloat   z,
                        gfloat   frequency,
                        gfloat  *left,
                        gfloat  *right);

G_END_DECLS
