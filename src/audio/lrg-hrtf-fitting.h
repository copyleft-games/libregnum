/* lrg-hrtf-fitting.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHrtfFitting: finds the measured head that hears most like the player.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-hrtf.h"
#include "lrg-wave-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_HRTF_FITTING (lrg_hrtf_fitting_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHrtfFitting, lrg_hrtf_fitting, LRG, HRTF_FITTING, GObject)

/**
 * lrg_hrtf_fitting_new:
 * @heads: (nullable) (array zero-terminated=1): names of lrg_hrtf_list_names() or
 *   paths of `.rhrtf` files, two or more, or %NULL for all there are
 * @seed: which order and which noise
 * @error: (nullable): return location for a #GError
 *
 * A short listening test.  Noise is played by one head after the other, and each
 * time the player says where it came from.  The head with which they are wrong
 * least hears most like them.
 *
 * It goes in rounds.  In one, every head that is still in it plays from the same
 * six directions, in an order of its own.  After it the worse half is out, and who
 * is clearly worse than the best.  The last two play three rounds at most.  With six
 * heads that makes 90 answers at most.
 *
 * Of heads that are as good as each other the one named first wins; for %NULL
 * that is "ku100".
 *
 * It reads the heads, which takes some hundredths of a second for each.
 *
 * Returns: (transfer full) (nullable): a new #LrgHrtfFitting, or %NULL with
 *   %LRG_HRTF_ERROR_INVALID for fewer than two heads or the same one twice, or what
 *   reading one says
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtfFitting * lrg_hrtf_fitting_new (const gchar * const  *heads,
                                       guint64               seed,
                                       GError              **error);

/**
 * lrg_hrtf_fitting_get_trial:
 * @self: an #LrgHrtfFitting
 * @out_direction: (out caller-allocates) (array fixed-size=3) (optional): where it
 *   comes from: x right, y up, z back, of length 1
 *
 * What is played now.  Not for the player's eyes before they answered.
 *
 * Returns: (transfer none) (nullable): the head that plays, or %NULL when it is over
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_hrtf_fitting_get_trial (LrgHrtfFitting *self,
                                          gfloat         *out_direction);

/**
 * lrg_hrtf_fitting_render:
 * @self: an #LrgHrtfFitting
 * @rate: samples a second, 8000 to 192000
 *
 * The sound of this trial: three bursts of noise, a second in all, as loud with every
 * head.  It is the same each time until an answer is given, so a player may hear it
 * again.  Play it with headphones and with nothing else on it.
 *
 * It takes some hundredths of a second for a head that plays for the first time.
 *
 * Returns: (transfer full) (nullable): two channels, or %NULL when it is over
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgWaveData * lrg_hrtf_fitting_render (LrgHrtfFitting *self,
                                       guint           rate);

/**
 * lrg_hrtf_fitting_answer:
 * @self: an #LrgHrtfFitting
 * @direction: (nullable) (array fixed-size=3): where the player heard it, of any
 *   length, or %NULL when they cannot say or heard it inside of their head
 *
 * Takes an answer and goes on to the next trial.
 *
 * Returns: whether there is a next one
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hrtf_fitting_answer (LrgHrtfFitting *self,
                                  const gfloat   *direction);

/**
 * lrg_hrtf_fitting_get_n_answers:
 * @self: an #LrgHrtfFitting
 *
 * Returns: how many answers were given
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_fitting_get_n_answers (LrgHrtfFitting *self);

/**
 * lrg_hrtf_fitting_get_n_left:
 * @self: an #LrgHrtfFitting
 *
 * Returns: how many are still to come at most; 0 when it is over
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_fitting_get_n_left (LrgHrtfFitting *self);

/**
 * lrg_hrtf_fitting_get_best:
 * @self: an #LrgHrtfFitting
 * @out_certainty: (out) (optional): how sure that is, 0.5 for not at all to 1
 *
 * The best head so far.  A player may stop at any time.
 *
 * Returns: (transfer none): its name or path, as it was given
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_hrtf_fitting_get_best (LrgHrtfFitting *self,
                                         gdouble        *out_certainty);

/**
 * lrg_hrtf_fitting_get_score:
 * @self: an #LrgHrtfFitting
 * @head: a head of the test
 * @out_angle: (out) (optional): degrees between where it was and where it was heard,
 *   on the average; 90 for each that could not be told
 * @out_front_back: (out) (optional): the part, 0 to 1, that was heard in front for
 *   behind or behind for in front, of those where there is a difference
 * @out_up_down: (out) (optional): the same for above and below
 *
 * How the player did with a head.
 *
 * Returns: how many answers there are for it; 0 also for one not in the test
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hrtf_fitting_get_score (LrgHrtfFitting *self,
                                  const gchar    *head,
                                  gdouble        *out_angle,
                                  gdouble        *out_front_back,
                                  gdouble        *out_up_down);

G_END_DECLS
