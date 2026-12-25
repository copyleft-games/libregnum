/* lrg-person-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed.
 */

#pragma once

#include "lrg-person.h"

G_BEGIN_DECLS

/* Starts lrg_person_build() in a thread; the next call of it waits for the
 * end.  Until then nothing else may look at the parts. */
G_GNUC_INTERNAL void _lrg_person_begin_build (LrgPerson *self);

/* For a level that is loaded: a person's parts can be made side by side, for
 * the asset cache.  How many jobs there are, and one of them. */
G_GNUC_INTERNAL guint _lrg_person_get_n_jobs (LrgPerson   *self);
G_GNUC_INTERNAL void  _lrg_person_prepare    (const gchar *path,
                                              guint        job);

/* Whether lrg_person_build() would have to wait for that thread. */
G_GNUC_INTERNAL gboolean _lrg_person_is_building (LrgPerson *self);

/* The baked picture of a part: 0 its colour, 1 its relief, 2 roughness; NULL without. */
G_GNUC_INTERNAL GrlImage *_lrg_person_get_part_image (LrgPerson *self,
                                                      guint      part,
                                                      guint      which);

G_END_DECLS
