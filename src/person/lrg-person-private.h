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

/* Whether lrg_person_build() would have to wait for that thread. */
G_GNUC_INTERNAL gboolean _lrg_person_is_building (LrgPerson *self);

G_END_DECLS
