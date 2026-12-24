/* lrg-path-tracer-look-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What photo mode asks an LrgPathTracer that follows a renderer.  Not
 * installed.
 */

#pragma once

#include "lrg-path-tracer.h"

G_BEGIN_DECLS

/* The stops of the renderer at the last capture, 0 without one. */
G_GNUC_INTERNAL
gfloat _lrg_path_tracer_get_stops (LrgPathTracer *self);

G_END_DECLS
