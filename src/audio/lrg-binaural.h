/* lrg-binaural.h - sound from every side, for headphones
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
#include "../lrg-types.h"
#include "../lrg-version.h"
#include "lrg-hrtf.h"

G_BEGIN_DECLS

/**
 * LRG_BINAURAL_BLOCK:
 *
 * Samples an #LrgBinaural works on at a time.
 *
 * Since: 0.41
 */
#define LRG_BINAURAL_BLOCK (256)

#define LRG_TYPE_BINAURAL (lrg_binaural_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBinaural, lrg_binaural, LRG, BINAURAL, GObject)

/**
 * lrg_binaural_new:
 * @head: (nullable): the head that hears, or %NULL for "ku100"
 * @rate: samples a second, 8000 to 192000
 * @n_sources: how many sounds get filters of their own, up to 256
 * @error: return location for a #GError
 *
 * Makes what turns sounds with directions into two channels for headphones.
 *
 * There are two ways in.  A sound that lrg_binaural_add() takes is filtered with
 * what @head hears from exactly there.  What lrg_binaural_add_around() takes goes
 * into one sound field of the third order that all share: that costs the same for
 * one as for hundreds, and is less sharp in place.  Both are as late as each other,
 * so a sound can be faded from one to the other.
 *
 * Directions are those of the world.  How the head is turned is said beside them
 * with lrg_binaural_turn(), from any thread, and counts from the next block on.
 *
 * It takes some hundredths of a second: not on the audio thread.
 *
 * Returns: (transfer full) (nullable): a new #LrgBinaural, or %NULL when no head
 *   is called "ku100"
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgBinaural * lrg_binaural_new (LrgHrtf  *head,
                                guint     rate,
                                guint     n_sources,
                                GError  **error);

/**
 * lrg_binaural_get_rate:
 * @self: an #LrgBinaural
 *
 * Returns: samples a second
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_binaural_get_rate (LrgBinaural *self);

/**
 * lrg_binaural_get_n_sources:
 * @self: an #LrgBinaural
 *
 * Returns: how many sounds can have filters of their own
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_binaural_get_n_sources (LrgBinaural *self);

/**
 * lrg_binaural_get_delay:
 * @self: an #LrgBinaural
 *
 * By how much everything comes out later than it went in, at the middle of the
 * head: the ear on the near side hears a sound before that.
 *
 * Returns: samples; 0.4 ms and 8
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
guint lrg_binaural_get_delay (LrgBinaural *self);

/**
 * lrg_binaural_set_head:
 * @self: an #LrgBinaural
 * @head: the head that hears from now on
 *
 * Changes the head while it plays, without a click.  Takes as long as
 * lrg_binaural_new(): not on the audio thread.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_binaural_set_head (LrgBinaural *self,
                            LrgHrtf     *head);

/**
 * lrg_binaural_get_head:
 * @self: an #LrgBinaural
 *
 * Returns: (transfer full): the head that was set last
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHrtf * lrg_binaural_get_head (LrgBinaural *self);

/**
 * lrg_binaural_turn:
 * @self: an #LrgBinaural
 * @forward: (array fixed-size=3): where the nose points
 * @up: (array fixed-size=3): where the top of the head points
 *
 * How the head is held.  Any thread may call this at any time; the audio thread
 * never waits for it.  Within a block it goes over from the last to the new.
 * What is no direction is ignored.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_binaural_turn (LrgBinaural  *self,
                        const gfloat *forward,
                        const gfloat *up);

/**
 * lrg_binaural_add:
 * @self: an #LrgBinaural
 * @source: which filter, below lrg_binaural_get_n_sources()
 * @samples: (array fixed-size=256): a block of a sound
 * @toward: (array fixed-size=3): where it comes from, in the world, at the end of
 *   the block; of any length
 *
 * Puts a block of a sound into a filter of its own.  Once in each block at most
 * for a @source; one that gets nothing is silent, and rings out.  On the audio
 * thread.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_binaural_add (LrgBinaural  *self,
                       guint         source,
                       const gfloat *samples,
                       const gfloat *toward);

/**
 * lrg_binaural_add_around:
 * @self: an #LrgBinaural
 * @samples: (array fixed-size=256): a block of a sound
 * @from: (array fixed-size=3): where it came from when the block began, in the
 *   world
 * @toward: (array fixed-size=3): and where when it ends
 *
 * Adds a block of a sound to the field that is shared.  As often as there are
 * sounds.  On the audio thread.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_binaural_add_around (LrgBinaural  *self,
                              const gfloat *samples,
                              const gfloat *from,
                              const gfloat *toward);

/**
 * lrg_binaural_is_idle:
 * @self: an #LrgBinaural
 * @source: which filter
 *
 * Whether nothing of a sound rings in a filter any more, so that another sound can
 * have it.  On the audio thread.
 *
 * Returns: %TRUE when it is silent
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_binaural_is_idle (LrgBinaural *self,
                               guint        source);

/**
 * lrg_binaural_render:
 * @self: an #LrgBinaural
 * @out: (inout) (array fixed-size=512): left and right by turns; it is added to
 *   what is there
 *
 * What the two ears hear of the block that was put in.  On the audio thread; it
 * neither allocates nor locks.
 *
 * Returns: %FALSE when it was silent and nothing was added
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_binaural_render (LrgBinaural *self,
                              gfloat      *out);

/**
 * lrg_binaural_clear:
 * @self: an #LrgBinaural
 *
 * Drops everything that still rings.  On the audio thread.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_binaural_clear (LrgBinaural *self);

G_END_DECLS
