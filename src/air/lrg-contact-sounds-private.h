/* lrg-contact-sounds-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-contact-sounds.h"

G_BEGIN_DECLS

/* What a body of a level is made of: its surface component or one above it,
 * the material of what it is a piece of, the name of its entity. */
G_GNUC_INTERNAL LrgImpactMaterial _lrg_air_body_material (LrgWorld3D *world,
                                                          guint       body);

G_END_DECLS
