/* lrg-squeeze-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bytes made shorter for a message, and back again without trusting them.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Raw deflate, without a header or a sum. */
G_GNUC_INTERNAL GByteArray * _lrg_squeeze   (const guint8 *data,
                                             gsize         size);
/* NULL when these are not bytes of _lrg_squeeze(), have something after them, or do not come
 * to @size bytes to the last. */
G_GNUC_INTERNAL GByteArray * _lrg_unsqueeze (const guint8 *data,
                                             gsize         n,
                                             gsize         size);

G_END_DECLS
