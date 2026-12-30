/* lrg-crumple-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCrumpleSound: sheet metal that folds, and panes that burst.
 *
 * docs/modules/automotive/sound.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_CRUMPLE_SOUND (lrg_crumple_sound_get_type ())

/**
 * LrgCrumpleSound:
 *
 * A crash, as loud as the work that bends the metal.
 *
 * It is an #LrgAudioSource of pascal at 1 m. All that is set may be set from any thread and
 * as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCrumpleSound, lrg_crumple_sound, LRG, CRUMPLE_SOUND, GObject)

/**
 * lrg_crumple_sound_new:
 * @rate: Hz that it will be rendered at
 * @seed: another one folds elsewhere
 *
 * Returns: (transfer full): a new #LrgCrumpleSound, silent
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCrumpleSound * lrg_crumple_sound_new (guint   rate,
                                         guint32 seed);

/**
 * lrg_crumple_sound_set:
 * @self: an #LrgCrumpleSound
 * @watts: J that bend the metal in each second: what #LrgCrumpleLedger.bent grows by
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_sound_set (LrgCrumpleSound *self,
                            gfloat           watts);

/**
 * lrg_crumple_sound_shatter:
 * @self: an #LrgCrumpleSound
 * @area: m2 of glass
 *
 * A pane of hardened glass bursts now, and its crumbs fall.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_crumple_sound_shatter (LrgCrumpleSound *self,
                                gfloat           area);

G_END_DECLS
