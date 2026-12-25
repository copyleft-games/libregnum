/* lrg-liquid-box-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The part of the grid that holds particles, found on the graphics card, so that
 * its programs work there and not in all of an empty box.  Private.
 */

#pragma once

#include <glib.h>

#include "../graphics/lrg-gpu-compute.h"

G_BEGIN_DECLS

typedef struct _LiquidBox LiquidBox;

/* NULL without an error when the card binds too few buffers: all of the grid is
 * worked on then, which every function here does for NULL. */
G_GNUC_INTERNAL LiquidBox *     _lrg_liquid_box_new      (LrgGpuCompute  *compute,
                                                          const gint     *n,
                                                          const gfloat   *origin,
                                                          gfloat          dx);
G_GNUC_INTERNAL void            _lrg_liquid_box_free     (LiquidBox      *self);

/* A program for the nodes of the grid, in groups of 4 x 4 x 4, that takes its
 * node from ivec3(gl_GlobalInvocationID). */
G_GNUC_INTERNAL LrgGpuProgram * _lrg_liquid_box_program  (LiquidBox           *self,
                                                          LrgGpuCompute       *compute,
                                                          const gchar         *name,
                                                          const gchar         *source,
                                                          const gchar * const *defines,
                                                          GError             **error);

/* What such programs work on from now on: where the particles are and were at
 * the last call, or all of the grid. */
G_GNUC_INTERNAL void            _lrg_liquid_box_find     (LiquidBox      *self,
                                                          LrgGpuBuffer   *particles,
                                                          guint           slots);
G_GNUC_INTERNAL void            _lrg_liquid_box_open     (LiquidBox      *self);

/* A program for @count things in groups of 64, that takes their numbers from
 * LIQUID_ITEM.  A driver need not run more than 65535 groups in a row, so there
 * are rows of them. */
#define LIQUID_ROW  (8192)
#define LIQUID_ITEM "int(gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * 524288u)"

G_GNUC_INTERNAL void            _lrg_liquid_run_items    (LrgGpuCompute  *compute,
                                                          LrgGpuProgram  *program,
                                                          guint           count);

G_GNUC_INTERNAL void            _lrg_liquid_box_run      (LiquidBox      *self,
                                                          LrgGpuCompute  *compute,
                                                          LrgGpuProgram  *program,
                                                          const gint     *n);

G_END_DECLS
