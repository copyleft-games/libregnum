/* lrg-bt-node.h
 *
 * Copyright 2024 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Base class for behavior tree nodes.
 */

#ifndef LRG_BT_NODE_H
#define LRG_BT_NODE_H

#include <glib-object.h>
#include "lrg-version.h"
#include "lrg-types.h"
#include "lrg-enums.h"
#include "lrg-blackboard.h"
#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

#define LRG_TYPE_BT_NODE (lrg_bt_node_get_type ())

G_DECLARE_DERIVABLE_TYPE (LrgBTNode, lrg_bt_node, LRG, BT_NODE, GObject)

/**
 * LrgBTNodeClass:
 * @tick: Execute one tick of the node
 * @reset: Reset node state
 * @abort: Abort running node
 * @save_state: write what the node keeps between two ticks, but not its status; nothing
 *   by default (Since: 0.43)
 * @load_state: read back what @save_state wrote; %FALSE when it is damaged (Since: 0.43)
 *
 * The class structure for #LrgBTNode.
 */
struct _LrgBTNodeClass
{
    GObjectClass parent_class;

    /* Virtual methods */
    LrgBTStatus  (*tick)   (LrgBTNode     *self,
                            LrgBlackboard *blackboard,
                            gfloat         delta_time);

    void         (*reset)  (LrgBTNode     *self);

    void         (*abort)  (LrgBTNode     *self);

    void         (*save_state) (LrgBTNode      *self,
                                LrgStateBuffer *buffer);

    gboolean     (*load_state) (LrgBTNode      *self,
                                LrgBlackboard  *blackboard,
                                LrgStateBuffer *buffer);

    /* Reserved for future expansion */
    gpointer _reserved[6];
};

/**
 * lrg_bt_node_get_name:
 * @self: an #LrgBTNode
 *
 * Gets the node name.
 *
 * Returns: (transfer none) (nullable): The node name
 */
LRG_AVAILABLE_IN_ALL
const gchar *       lrg_bt_node_get_name             (LrgBTNode *self);

/**
 * lrg_bt_node_set_name:
 * @self: an #LrgBTNode
 * @name: (nullable): The node name
 *
 * Sets the node name.
 */
LRG_AVAILABLE_IN_ALL
void                lrg_bt_node_set_name             (LrgBTNode   *self,
                                                      const gchar *name);

/**
 * lrg_bt_node_get_status:
 * @self: an #LrgBTNode
 *
 * Gets the current status of the node.
 *
 * Returns: The node status
 */
LRG_AVAILABLE_IN_ALL
LrgBTStatus         lrg_bt_node_get_status           (LrgBTNode *self);

/**
 * lrg_bt_node_tick:
 * @self: an #LrgBTNode
 * @blackboard: The shared blackboard
 * @delta_time: Time since last tick
 *
 * Executes one tick of the node.
 *
 * Returns: The result status
 */
LRG_AVAILABLE_IN_ALL
LrgBTStatus         lrg_bt_node_tick                 (LrgBTNode     *self,
                                                      LrgBlackboard *blackboard,
                                                      gfloat         delta_time);

/**
 * lrg_bt_node_reset:
 * @self: an #LrgBTNode
 *
 * Resets the node to its initial state.
 */
LRG_AVAILABLE_IN_ALL
void                lrg_bt_node_reset                (LrgBTNode *self);

/**
 * lrg_bt_node_abort:
 * @self: an #LrgBTNode
 *
 * Aborts a running node.
 */
LRG_AVAILABLE_IN_ALL
void                lrg_bt_node_abort                (LrgBTNode *self);

/**
 * lrg_bt_node_is_running:
 * @self: an #LrgBTNode
 *
 * Checks if the node is currently running.
 *
 * Returns: %TRUE if running
 */
LRG_AVAILABLE_IN_ALL
gboolean            lrg_bt_node_is_running           (LrgBTNode *self);

/**
 * lrg_bt_node_get_tick_count:
 * @self: an #LrgBTNode
 *
 * How many times the node has been ticked since it was created (resets do
 * not clear it). Debug views compare it before and after a tree tick to
 * tell which nodes the tick visited (see lrg_bt_runner_get_node_visited()).
 *
 * Returns: the tick count
 *
 * Since: 0.9.0
 */
LRG_AVAILABLE_IN_ALL
guint64             lrg_bt_node_get_tick_count       (LrgBTNode *self);

/**
 * lrg_bt_node_save_state:
 * @self: an #LrgBTNode
 * @buffer: where to
 *
 * Writes the node and all below it as they are between two ticks.  #LrgBehaviorTree and
 * #LrgBtRunner do it for whole trees; a composite or a decorator of a game's own calls it
 * for what it holds besides its children.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void                lrg_bt_node_save_state           (LrgBTNode      *self,
                                                      LrgStateBuffer *buffer);

/**
 * lrg_bt_node_load_state:
 * @self: an #LrgBTNode
 * @blackboard: the blackboard that it is ticked with
 * @buffer: what lrg_bt_node_save_state() wrote for the same tree
 *
 * Puts the node and all below it back.
 *
 * Returns: %FALSE when the state is damaged or that of another tree; part of the tree may
 *   have changed then
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean            lrg_bt_node_load_state           (LrgBTNode      *self,
                                                      LrgBlackboard  *blackboard,
                                                      LrgStateBuffer *buffer);

G_END_DECLS

#endif /* LRG_BT_NODE_H */
