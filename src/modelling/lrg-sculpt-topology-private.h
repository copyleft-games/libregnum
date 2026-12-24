/* lrg-sculpt-topology-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What lrg-sculpt-core.c and lrg-sculpt-refine.c share.
 */

#pragma once

#include "lrg-sculpt-core-private.h"

G_BEGIN_DECLS

/* in vertex_flags and tri_flags, next to the bits of recorded channels:
 * removed, but still holding its number until the end of the call */
#define SC_DEAD (1 << 7)

G_GNUC_INTERNAL guint _lrg_sculpt_list_add (ScList  *list,
                                            guint32  item);

G_GNUC_INTERNAL void _lrg_sculpt_core_reserve (LrgSculptCore *self,
                                               guint          n_vertices,
                                               guint          n_triangles);

/* Cuts leaves that are too large, and makes loose boxes tight. */
G_GNUC_INTERNAL void _lrg_sculpt_core_tidy_leaves (LrgSculptCore *self);
G_GNUC_INTERNAL void _lrg_sculpt_core_split_leaves (LrgSculptCore *self);

G_GNUC_INTERNAL void _lrg_sculpt_core_attach_point (LrgSculptCore *self,
                                                    guint32        point,
                                                    guint32        leaf);
G_GNUC_INTERNAL void _lrg_sculpt_core_detach_point (LrgSculptCore *self,
                                                    guint32        point);
G_GNUC_INTERNAL void _lrg_sculpt_core_attach_triangle (LrgSculptCore *self,
                                                       guint32        t,
                                                       guint32        leaf);
G_GNUC_INTERNAL void _lrg_sculpt_core_detach_triangle (LrgSculptCore *self,
                                                       guint32        t);
G_GNUC_INTERNAL void _lrg_sculpt_core_link_corner (LrgSculptCore *self,
                                                   guint32        corner);
G_GNUC_INTERNAL void _lrg_sculpt_core_unlink_corner (LrgSculptCore *self,
                                                     guint32        corner);

/* Call before changing, adding (with the next number) or removing one. */
G_GNUC_INTERNAL void _lrg_sculpt_core_record_vertex (LrgSculptCore *self,
                                                     guint32        v);
G_GNUC_INTERNAL void _lrg_sculpt_core_record_triangle (LrgSculptCore *self,
                                                       guint32        t);

G_GNUC_INTERNAL void _lrg_sculpt_core_set_submesh_counts (LrgSculptCore *self,
                                                          const guint32 *counts);

G_GNUC_INTERNAL gdouble _lrg_sculpt_segment_distance2 (const gdouble *p,
                                                       const gfloat  *a,
                                                       const gfloat  *b);

G_END_DECLS
