/* lrg-person-near-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People as something that hair touches.  Not installed.
 */

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

/* Tells the module "groom" where people are; once is enough. */
G_GNUC_INTERNAL
void _lrg_person_near_tell (void);

G_END_DECLS
