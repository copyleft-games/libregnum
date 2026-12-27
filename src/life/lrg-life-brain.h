/* lrg-life-brain.h - leaves of behaviour trees for creatures
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A creature decides by itself what it does.  A tree on top of that (the `ai` component on
 * the entity of a `creature3d`, or one a game ticks) asks how it is, what it has noticed,
 * and sends it somewhere:
 *
 * |[
 * type: selector
 * children:
 *   - type: sequence
 *     children:
 *       - {type: life_knows, props: {kind: fire}}
 *       - {type: life_go, props: {keep: 8, pace: 4}}
 *   - type: life_free
 * ]|
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ai/lrg-blackboard.h"
#include "../ai/lrg-bt-node.h"
#include "lrg-life.h"

G_BEGIN_DECLS

/**
 * LRG_LIFE_KEY_LIFE:
 *
 * Object, input: the #LrgLife the creature is in.
 *
 * Since: 0.43
 */
#define LRG_LIFE_KEY_LIFE "life.life"

/**
 * LRG_LIFE_KEY_ID:
 *
 * Int, input: the number of the creature.
 *
 * Since: 0.43
 */
#define LRG_LIFE_KEY_ID "life.id"

/**
 * LRG_LIFE_KEY_WHERE:
 *
 * Vector (float keys ending in `.x`, `.y` and `.z`), written by #LrgBTLifeKnows and read by
 * #LrgBTLifeGo: where that is.
 *
 * Since: 0.43
 */
#define LRG_LIFE_KEY_WHERE "life.where"

/**
 * LRG_LIFE_KEY_WHO:
 *
 * Int, written by #LrgBTLifeKnows: the creature it knows of, 0 for what is none.
 *
 * Since: 0.43
 */
#define LRG_LIFE_KEY_WHO "life.who"

/**
 * lrg_life_brain_set_creature:
 * @blackboard: what a tree is ticked with
 * @life: where the creature is
 * @id: its number
 *
 * Says for whom the tree thinks.  With the `ai` component beside a `creature3d` that is not
 * needed.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_brain_set_creature (LrgBlackboard *blackboard,
                                  LrgLife       *life,
                                  guint          id);

/**
 * lrg_life_brain_register_node_types:
 *
 * Makes `life_needs`, `life_knows`, `life_go` and `life_free` known to `.rbt` files.  The
 * first `creature3d` does it by itself; a second time does nothing.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_brain_register_node_types (void);

#define LRG_TYPE_BT_LIFE_NEEDS (lrg_bt_life_needs_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTLifeNeeds, lrg_bt_life_needs, LRG, BT_LIFE_NEEDS, LrgBTNode)

/**
 * lrg_bt_life_needs_new:
 * @need: which one
 * @above: how urgent it has to be, 0 to 1
 *
 * `life_needs`: succeeds while the need is at least that urgent.
 *
 * Returns: (transfer full): a new #LrgBTLifeNeeds
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgBTLifeNeeds * lrg_bt_life_needs_new (LrgLifeNeed need,
                                        gdouble     above);

#define LRG_TYPE_BT_LIFE_KNOWS (lrg_bt_life_knows_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTLifeKnows, lrg_bt_life_knows, LRG, BT_LIFE_KNOWS, LrgBTNode)

/**
 * lrg_bt_life_knows_new:
 * @kind: (nullable): what: a species, "fire", "shot"; %NULL for anything
 * @certainty: how sure it has to be of it, 0 to 1
 *
 * `life_knows`: succeeds while the creature knows of one, and writes %LRG_LIFE_KEY_WHERE and
 * %LRG_LIFE_KEY_WHO of the one it fears most.
 *
 * Returns: (transfer full): a new #LrgBTLifeKnows
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgBTLifeKnows * lrg_bt_life_knows_new (const gchar *kind,
                                        gdouble      certainty);

#define LRG_TYPE_BT_LIFE_GO (lrg_bt_life_go_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTLifeGo, lrg_bt_life_go, LRG, BT_LIFE_GO, LrgBTNode)

/**
 * lrg_bt_life_go_new:
 * @key: (nullable): the vector on the blackboard to go to, %NULL for %LRG_LIFE_KEY_WHERE
 * @pace: how fast, m/s; 0 for a walk
 * @keep: how far from there it stays, m
 *
 * `life_go`: sends the creature there with lrg_life_send() and runs until it has come, or
 * fails when it is dead or there is no such place.  When the tree turns to something else,
 * the creature is let go.
 *
 * Returns: (transfer full): a new #LrgBTLifeGo
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgBTLifeGo * lrg_bt_life_go_new (const gchar *key,
                                  gdouble      pace,
                                  gdouble      keep);

#define LRG_TYPE_BT_LIFE_FREE (lrg_bt_life_free_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTLifeFree, lrg_bt_life_free, LRG, BT_LIFE_FREE, LrgBTNode)

/**
 * lrg_bt_life_free_new:
 *
 * `life_free`: lets the creature do what it wants, and succeeds.  The last child of a
 * selector usually.
 *
 * Returns: (transfer full): a new #LrgBTLifeFree
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgBTLifeFree * lrg_bt_life_free_new (void);

G_END_DECLS
