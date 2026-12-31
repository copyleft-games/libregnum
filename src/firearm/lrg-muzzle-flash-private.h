/* lrg-muzzle-flash-private.h - what burns before a muzzle
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/* m: how long the flame is that @gas kg at @pressure Pa make as the bullet leaves */
G_GNUC_INTERNAL gdouble       _lrg_muzzle_flash_get_length (gdouble gas,
                                                            gdouble pressure);
/* A flame of 1 m along -Z, as crossed sheets with colours that fade out; to be added to the
 * picture.  Each @luck gives another one. */
G_GNUC_INTERNAL LrgMeshData * _lrg_muzzle_flash_make_mesh  (guint32 luck);

G_END_DECLS
