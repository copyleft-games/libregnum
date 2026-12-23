/* lrg-cpu-affinity-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Work that has nothing to do with frames wants all cores, not only those
 * the main thread is kept on.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Lets the calling thread, and threads it creates afterwards, run wherever the
 * process could before lrg_cpu_affinity_pin_to_performance_cores(), which
 * stays remembered.  Returns: whether there was a pin */
gboolean _lrg_cpu_affinity_widen (void);

G_END_DECLS
