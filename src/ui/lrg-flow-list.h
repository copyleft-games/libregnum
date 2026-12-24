/* lrg-flow-list.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlowList: a virtualised list whose rows have their own heights.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "lrg-container.h"

G_BEGIN_DECLS

#define LRG_TYPE_FLOW_LIST (lrg_flow_list_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFlowList, lrg_flow_list, LRG, FLOW_LIST, LrgContainer)

/**
 * LrgFlowListCreateFunc:
 * @self: the list
 * @item: (type GObject): the model item to show
 * @user_data: user data
 *
 * Makes the row of @item. The list gives it its width, asks for its
 * preferred height and keeps it only while it is on screen or near.
 *
 * Returns: (transfer full): the row
 */
typedef LrgWidget * (*LrgFlowListCreateFunc) (LrgFlowList *self,
                                              gpointer     item,
                                              gpointer     user_data);

/**
 * LrgFlowListRebindFunc:
 * @self: the list
 * @row: the row at a position whose item was replaced or changed
 * @item: (type GObject): the item now there
 * @user_data: user data
 *
 * Updates @row in place, keeping its state and animations.
 *
 * Returns: %FALSE to have a new row made instead
 */
typedef gboolean (*LrgFlowListRebindFunc) (LrgFlowList *self,
                                           LrgWidget   *row,
                                           gpointer     item,
                                           gpointer     user_data);

LRG_AVAILABLE_IN_ALL
LrgFlowList * lrg_flow_list_new              (void);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_set_funcs        (LrgFlowList           *self,
                                              LrgFlowListCreateFunc  create,
                                              LrgFlowListRebindFunc  rebind,
                                              gpointer               user_data,
                                              GDestroyNotify         destroy);

LRG_AVAILABLE_IN_ALL
GListModel *  lrg_flow_list_get_model        (LrgFlowList *self);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_set_model        (LrgFlowList *self,
                                              GListModel  *model);

LRG_AVAILABLE_IN_ALL
gboolean      lrg_flow_list_get_stick_to_end (LrgFlowList *self);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_set_stick_to_end (LrgFlowList *self,
                                              gboolean     stick);

LRG_AVAILABLE_IN_ALL
gfloat        lrg_flow_list_get_row_spacing  (LrgFlowList *self);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_set_row_spacing  (LrgFlowList *self,
                                              gfloat       spacing);

LRG_AVAILABLE_IN_ALL
gboolean      lrg_flow_list_get_at_end       (LrgFlowList *self);

LRG_AVAILABLE_IN_ALL
gboolean      lrg_flow_list_get_visible_range (LrgFlowList *self,
                                               guint       *first,
                                               guint       *last);

LRG_AVAILABLE_IN_ALL
LrgWidget *   lrg_flow_list_get_row          (LrgFlowList *self,
                                              guint        index);

LRG_AVAILABLE_IN_ALL
guint         lrg_flow_list_get_n_rows       (LrgFlowList *self);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_scroll_by        (LrgFlowList *self,
                                              gfloat       distance,
                                              gboolean     animate);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_scroll_to        (LrgFlowList *self,
                                              guint        index,
                                              gfloat       align,
                                              gboolean     animate);

LRG_AVAILABLE_IN_ALL
void          lrg_flow_list_scroll_to_end    (LrgFlowList *self,
                                              gboolean     animate);

G_END_DECLS
