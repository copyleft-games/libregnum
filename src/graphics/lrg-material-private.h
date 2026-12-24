/* lrg-material-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-material.h"

G_BEGIN_DECLS

/* Whether the texture @slot draws with was set with
 * lrg_material_set_texture(), here or in a parent, and so is not the
 * picture of the slot's reference. */
G_GNUC_INTERNAL gboolean _lrg_material_has_runtime_texture (LrgMaterial     *self,
                                                            LrgMaterialSlot  slot);

G_END_DECLS
