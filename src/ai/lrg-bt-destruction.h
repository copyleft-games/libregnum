/* lrg-bt-destruction.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Behaviour-tree leaves for agents in a destructible world.
 *
 * Three conditions read the facts an #LrgDestructionSense writes to the
 * agent's blackboard (#LrgBTHeardBlast, #LrgBTCoverIntact,
 * #LrgBTIsUnsafe) and one action, #LrgBTBreach, asks the breach planner
 * for a way through and shoots it open by queueing damage events into
 * the #LrgDestructionWorld.
 *
 * Like every leaf of the module they are #LrgBTNode subclasses that get
 * everything about the agent from the blackboard they are ticked with:
 * the conditions need nothing but the sense's keys; the breach action
 * finds the destruction world as a blackboard object and its start,
 * goal and weapon as blackboard values (the `breach.` keys below). So
 * one tree serves any number of agents, and the leaves load from `.rbt`
 * files once lrg_bt_destruction_register_node_types() ran.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-bt-node.h"
#include "lrg-blackboard.h"
#include "lrg-breach-planner.h"
#include "lrg-destruction-sense.h"

G_BEGIN_DECLS

/* --------------------------------------------------------------------------
 * Blackboard keys of the breach action
 * -------------------------------------------------------------------------- */

/**
 * LRG_BREACH_KEY_WORLD:
 *
 * Object, input: the #LrgDestructionWorld to plan in and to damage.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_WORLD "breach.world"

/**
 * LRG_BREACH_KEY_START:
 *
 * Vector, input: where the attacker stands. A vector key is three float
 * keys, the name plus `.x`, `.y` and `.z`
 * (lrg_bt_destruction_set_vector()).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_START "breach.start"

/**
 * LRG_BREACH_KEY_GOAL:
 *
 * Vector, input: where the attacker wants to be.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_GOAL "breach.goal"

/**
 * LRG_BREACH_KEY_WEAPON:
 *
 * The prefix of the attacker's keys, written by
 * lrg_bt_destruction_set_attacker(): ints `.kind`, `.type`, `.falloff`,
 * `.instigator`; floats `.energy`, `.impulse`, `.radius`, `.rate`
 * (hits per second), `.walk-speed`, `.corridor-radius`, `.detour`.
 * `.kind`, `.type`, `.energy`, `.radius` and `.rate` are required; the
 * others default as in lrg_breach_attacker_new().
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_WEAPON "breach.weapon"

/**
 * LRG_BREACH_KEY_AROUND_LENGTH:
 *
 * Float, input, optional: the length of the walking path round the
 * obstacles (the agent's pathfinder result); negative or missing means
 * there is none.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_AROUND_LENGTH "breach.around-length"

/**
 * LRG_BREACH_KEY_DECISION:
 *
 * Int, output: the #LrgBreachDecision of the last plan.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_DECISION "breach.decision"

/**
 * LRG_BREACH_KEY_TARGET_ID:
 *
 * String, output: the id of the obstacle being opened ("" for none).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_TARGET_ID "breach.target-id"

/**
 * LRG_BREACH_KEY_TARGET:
 *
 * Vector, output: the point being hit.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_TARGET "breach.target"

/**
 * LRG_BREACH_KEY_VIA:
 *
 * Vector, output: the point to walk through once the obstacle is open
 * (the middle of the opening; the goal on the straight line).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_VIA "breach.via"

/**
 * LRG_BREACH_KEY_HITS_LEFT:
 *
 * Int, output: planned hits not fired yet (0 once the plan's count is
 * spent, also when the obstacle needs a few more than planned).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_HITS_LEFT "breach.hits-left"

/**
 * LRG_BREACH_KEY_HITS_FIRED:
 *
 * Int, output: hits fired in this run.
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_HITS_FIRED "breach.hits-fired"

/**
 * LRG_BREACH_KEY_TIME:
 *
 * Float, output: the plan's seconds for going through (-1 = impossible).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_TIME "breach.time"

/**
 * LRG_BREACH_KEY_AROUND_TIME:
 *
 * Float, output: the plan's seconds for walking round (-1 = no path).
 *
 * Since: 0.17
 */
#define LRG_BREACH_KEY_AROUND_TIME "breach.around-time"

/* --------------------------------------------------------------------------
 * Blackboard helpers
 * -------------------------------------------------------------------------- */

/**
 * lrg_bt_destruction_set_vector:
 * @blackboard: a blackboard
 * @key: the vector's name (for instance %LRG_BREACH_KEY_START)
 * @vector: (array fixed-size=3): the value
 *
 * Writes a vector as the three float keys `key.x`, `key.y`, `key.z`.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_destruction_set_vector (LrgBlackboard *blackboard,
                               const gchar   *key,
                               const gdouble *vector);

/**
 * lrg_bt_destruction_get_vector:
 * @blackboard: a blackboard
 * @key: the vector's name
 * @vector: (out caller-allocates) (array fixed-size=3): the value
 *
 * Reads a vector written by lrg_bt_destruction_set_vector().
 *
 * Returns: %TRUE when all three keys exist
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_bt_destruction_get_vector (LrgBlackboard *blackboard,
                               const gchar   *key,
                               gdouble       *vector);

/**
 * lrg_bt_destruction_set_attacker:
 * @blackboard: a blackboard
 * @attacker: what the agent can do
 *
 * Writes every field of @attacker under %LRG_BREACH_KEY_WEAPON.
 * Blackboard floats are single precision; energies up to 16 MJ keep
 * their exact joule.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_destruction_set_attacker (LrgBlackboard           *blackboard,
                                 const LrgBreachAttacker *attacker);

/**
 * lrg_bt_destruction_get_attacker:
 * @blackboard: a blackboard
 * @attacker: (out caller-allocates): the attacker read
 *
 * Reads the attacker under %LRG_BREACH_KEY_WEAPON; optional keys that
 * are missing get the defaults of lrg_breach_attacker_new().
 *
 * Returns: %TRUE when the required keys exist and the result is valid
 *   (lrg_breach_attacker_validate())
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_bt_destruction_get_attacker (LrgBlackboard     *blackboard,
                                 LrgBreachAttacker *attacker);

/**
 * lrg_bt_destruction_register_node_types:
 *
 * Makes the four leaves available to `.rbt` behaviour-tree files
 * (lrg_bt_register_node_type()) as `heard_blast` (key `threshold`),
 * `cover_intact` (key `max_state`), `is_unsafe` and `breach` (key
 * `max_hits_factor`). Call it once before loading such a file; calling
 * it again is harmless.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_destruction_register_node_types (void);

/* --------------------------------------------------------------------------
 * LrgBTHeardBlast
 * -------------------------------------------------------------------------- */

#define LRG_TYPE_BT_HEARD_BLAST (lrg_bt_heard_blast_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTHeardBlast, lrg_bt_heard_blast, LRG, BT_HEARD_BLAST, LrgBTNode)

/**
 * lrg_bt_heard_blast_new:
 * @threshold: the threat level (0 .. 1) at which the agent is alarmed
 *
 * A condition that succeeds while %LRG_DESTRUCTION_KEY_THREAT is at or
 * above @threshold: the agent heard destruction recently enough, loudly
 * enough. It fails for an agent no sense writes to (the key is missing).
 *
 * Returns: (transfer full): a new #LrgBTHeardBlast
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBTHeardBlast *
lrg_bt_heard_blast_new (gfloat threshold);

/**
 * lrg_bt_heard_blast_get_threshold:
 * @self: an #LrgBTHeardBlast
 *
 * Returns: the threshold
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_bt_heard_blast_get_threshold (LrgBTHeardBlast *self);

/**
 * lrg_bt_heard_blast_set_threshold:
 * @self: an #LrgBTHeardBlast
 * @threshold: the threat level at which the agent is alarmed (0 .. 1)
 *
 * Sets the threshold (the `threshold` property).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_heard_blast_set_threshold (LrgBTHeardBlast *self,
                                  gfloat           threshold);

/* --------------------------------------------------------------------------
 * LrgBTCoverIntact
 * -------------------------------------------------------------------------- */

#define LRG_TYPE_BT_COVER_INTACT (lrg_bt_cover_intact_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTCoverIntact, lrg_bt_cover_intact, LRG, BT_COVER_INTACT, LrgBTNode)

/**
 * lrg_bt_cover_intact_new:
 *
 * A condition that succeeds while the agent has registered cover that
 * still stands: %LRG_DESTRUCTION_KEY_COVER_LOST is %FALSE and
 * %LRG_DESTRUCTION_KEY_COVER_STATE is between 0 and the `max-state`
 * property (default %LRG_DESTRUCTIBLE_STATE_BROKEN: anything short of
 * destroyed; lower it to make agents leave cover that is merely damaged
 * or broken). It fails without cover and without a sense.
 *
 * Returns: (transfer full): a new #LrgBTCoverIntact
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBTCoverIntact *
lrg_bt_cover_intact_new (void);

/**
 * lrg_bt_cover_intact_get_max_state:
 * @self: an #LrgBTCoverIntact
 *
 * Returns: the worst #LrgDestructibleState (as an int) that still counts
 *   as intact cover
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_bt_cover_intact_get_max_state (LrgBTCoverIntact *self);

/**
 * lrg_bt_cover_intact_set_max_state:
 * @self: an #LrgBTCoverIntact
 * @max_state: the worst #LrgDestructibleState that still counts (0 .. 2)
 *
 * Sets the `max-state` property.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_cover_intact_set_max_state (LrgBTCoverIntact *self,
                                   gint              max_state);

/* --------------------------------------------------------------------------
 * LrgBTIsUnsafe
 * -------------------------------------------------------------------------- */

#define LRG_TYPE_BT_IS_UNSAFE (lrg_bt_is_unsafe_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTIsUnsafe, lrg_bt_is_unsafe, LRG, BT_IS_UNSAFE, LrgBTNode)

/**
 * lrg_bt_is_unsafe_new:
 *
 * A condition that succeeds while %LRG_DESTRUCTION_KEY_UNSAFE is %TRUE:
 * the agent stands in a damaged or broken structure. It fails without a
 * sense.
 *
 * Returns: (transfer full): a new #LrgBTIsUnsafe
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBTIsUnsafe *
lrg_bt_is_unsafe_new (void);

/* --------------------------------------------------------------------------
 * LrgBTBreach
 * -------------------------------------------------------------------------- */

#define LRG_TYPE_BT_BREACH (lrg_bt_breach_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBTBreach, lrg_bt_breach, LRG, BT_BREACH, LrgBTNode)

/**
 * lrg_bt_breach_new:
 *
 * An action that opens a way to the goal.
 *
 * On its first tick it reads %LRG_BREACH_KEY_WORLD,
 * %LRG_BREACH_KEY_START, %LRG_BREACH_KEY_GOAL, the attacker under
 * %LRG_BREACH_KEY_WEAPON and %LRG_BREACH_KEY_AROUND_LENGTH from the
 * blackboard, calls lrg_breach_planner_plan() and writes the plan to the
 * output keys. Then:
 *
 * - nothing in the way: it succeeds at once;
 * - walking round is no slower, no route can be opened, or an input is
 *   missing or invalid: it fails (the tree's next branch walks);
 * - otherwise it runs: every 1 / rate seconds it queues one hit
 *   (lrg_breach_plan_make_event(), lrg_destruction_world_queue_damage();
 *   never more than one a tick) until the obstacle is through, then
 *   succeeds. Through means: the obstacle is destroyed or gone from the
 *   world, or the corridor where the plan goes through it is open: none
 *   of its matter is left there (lrg_breach_planner_trace() over the
 *   plan's point and thickness, which asks the obstacle where its matter
 *   is, so a hole in a large wall counts as soon as the corridor fits
 *   through it). Only for an obstacle that does not implement the
 *   occupancy query, and so is one solid box to the trace, the older
 *   estimate is kept as a fallback: it also counts as through once it
 *   lost at least the plan's plug volume since the action started
 *   (counted from the world's `damaged` signal).
 *
 * It fails when the `max-hits-factor` property (default 3) times the
 * planned hits were fired without getting through. One run opens one
 * obstacle; on a route with several, run it again for the next.
 * Aborting or resetting it stops the shooting.
 *
 * Returns: (transfer full): a new #LrgBTBreach
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBTBreach *
lrg_bt_breach_new (void);

/**
 * lrg_bt_breach_get_plan:
 * @self: an #LrgBTBreach
 *
 * Returns: (transfer none) (nullable): the plan of the current or last
 *   run (for overlays), %NULL before the first
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const LrgBreachPlan *
lrg_bt_breach_get_plan (LrgBTBreach *self);

/**
 * lrg_bt_breach_get_hits_fired:
 * @self: an #LrgBTBreach
 *
 * Returns: the hits queued in the current or last run
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_bt_breach_get_hits_fired (LrgBTBreach *self);

/**
 * lrg_bt_breach_get_max_hits_factor:
 * @self: an #LrgBTBreach
 *
 * Returns: how many times the planned hits the action may fire before it
 *   gives up
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_bt_breach_get_max_hits_factor (LrgBTBreach *self);

/**
 * lrg_bt_breach_set_max_hits_factor:
 * @self: an #LrgBTBreach
 * @factor: the factor (>= 1)
 *
 * Sets the `max-hits-factor` property.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_bt_breach_set_max_hits_factor (LrgBTBreach *self,
                                   gfloat       factor);

G_END_DECLS
