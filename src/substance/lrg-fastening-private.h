/* lrg-fastening-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFastening and its built-in laws.
 */

#pragma once

#include "lrg-fastening.h"

G_BEGIN_DECLS

/* lrg-fastening-laws.c */
G_GNUC_INTERNAL void _lrg_fastening_register_built_in (void);
/* what nail, thread or glue of a law are made of when nobody says it */
G_GNUC_INTERNAL void _lrg_fastening_set_usual         (const gchar *law,
                                                       LrgStuff    *stuff);

G_END_DECLS
