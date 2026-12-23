/* lrg-mesh-data-bytes-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData as bytes, with arrays of numbers of the caller's own next to
 * it.
 */

#pragma once

#include "lrg-mesh-data.h"

G_BEGIN_DECLS

typedef struct
{
	const gchar   *name;
	const guint32 *numbers;
	gsize          n;
} LrgMeshNumbers;

/* Packs @mesh, or its difference from @base (nullable), with or without
 * its normals. */
G_GNUC_INTERNAL GBytes * _lrg_mesh_data_encode (const LrgMeshData    *mesh,
                                                const LrgMeshData    *base,
                                                gboolean              normals,
                                                const LrgMeshNumbers *numbers,
                                                guint                 n_numbers);

/* The same without packing, ten times as fast, for caches: another machine
 * may not be able to read it. */
G_GNUC_INTERNAL GBytes * _lrg_mesh_data_encode_plain (const LrgMeshData    *mesh,
                                                      const LrgMeshNumbers *numbers,
                                                      guint                 n_numbers);

/* The reverse of both.  @out_numbers (nullable) gets name -> GArray of guint32.
 * The mesh is valid, whatever the bytes are. */
G_GNUC_INTERNAL LrgMeshData * _lrg_mesh_data_decode (GBytes             *bytes,
                                                     const LrgMeshData  *base,
                                                     GHashTable        **out_numbers,
                                                     GError            **error);

G_END_DECLS
