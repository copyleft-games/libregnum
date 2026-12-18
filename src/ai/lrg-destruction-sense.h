/* lrg-destruction-sense.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionSense: tells AI agents that the world broke. It listens
 * to one #LrgDestructionWorld (applied damage events, state changes) and,
 * on the fixed step, writes what each registered agent would notice into
 * that agent's #LrgBlackboard under `destruction.` keys: the last blast
 * it heard and how loud, a threat level that decays, whether its cover
 * was destroyed, whether it stands in a structure that is coming apart,
 * whether something between it and its goal changed. Behaviour trees
 * read those keys (see lrg-bt-destruction.h).
 *
 * Signal handlers only queue; every fact is written in
 * lrg_destruction_sense_step(), in the order things happened, to agents
 * in registration order. The sense is #LrgSimStateful: its bytes hold
 * the queue, the event memory and every agent's facts, and loading them
 * writes the facts back to the blackboards.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-world.h"
#include "lrg-blackboard.h"

G_BEGIN_DECLS

/* --------------------------------------------------------------------------
 * Blackboard keys. Types are the blackboard's own: bool, int, float
 * (gfloat) and string. Every key is written on an agent's first step and
 * afterwards only when its value changes.
 * -------------------------------------------------------------------------- */

/**
 * LRG_DESTRUCTION_KEY_HEARD:
 *
 * Bool: %TRUE during a step in which the agent heard at least one damage
 * event, %FALSE again on the next step without one.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_HEARD "destruction.heard"

/**
 * LRG_DESTRUCTION_KEY_BLAST_X:
 *
 * Float: X of the last damage event the agent heard (world units). The
 * blast keys keep their values until the next event is heard.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_X "destruction.blast.x"

/**
 * LRG_DESTRUCTION_KEY_BLAST_Y:
 *
 * Float: Y of the last damage event the agent heard.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_Y "destruction.blast.y"

/**
 * LRG_DESTRUCTION_KEY_BLAST_Z:
 *
 * Float: Z of the last damage event the agent heard.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_Z "destruction.blast.z"

/**
 * LRG_DESTRUCTION_KEY_BLAST_ENERGY:
 *
 * Float: the energy in J of the last damage event the agent heard.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_ENERGY "destruction.blast.energy"

/**
 * LRG_DESTRUCTION_KEY_BLAST_LOUDNESS:
 *
 * Float: how loud the last heard event was at the agent, 0 .. 1 (see
 * lrg_destruction_sense_loudness()).
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_LOUDNESS "destruction.blast.loudness"

/**
 * LRG_DESTRUCTION_KEY_BLAST_TICK:
 *
 * Int: the destruction world's tick the last heard event was applied at
 * (the low 31 bits).
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_TICK "destruction.blast.tick"

/**
 * LRG_DESTRUCTION_KEY_BLAST_KIND:
 *
 * Int: the #LrgDamageKind of the last heard event; -1 before the first.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_BLAST_KIND "destruction.blast.kind"

/**
 * LRG_DESTRUCTION_KEY_THREAT:
 *
 * Float: the agent's threat level, 0 .. 1. Every heard event adds its
 * loudness (capped at 1); it decays by #LrgDestructionSense:threat-decay
 * a second.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_THREAT "destruction.threat"

/**
 * LRG_DESTRUCTION_KEY_COVER_LOST:
 *
 * Bool: %TRUE once the destructible registered as the agent's cover
 * (lrg_destruction_sense_set_cover()) is destroyed or gone from the
 * world. %FALSE while it stands and while no cover is registered.
 * Registering cover again re-evaluates it.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_COVER_LOST "destruction.cover-lost"

/**
 * LRG_DESTRUCTION_KEY_COVER_STATE:
 *
 * Int: the #LrgDestructibleState of the agent's cover; -1 without cover.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_COVER_STATE "destruction.cover-state"

/**
 * LRG_DESTRUCTION_KEY_UNSAFE:
 *
 * Bool: %TRUE while the agent stands inside the bounds (grown by
 * #LrgDestructionSense:unsafe-margin) of a destructible whose state is
 * damaged or broken: something that took hits and may come down.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_UNSAFE "destruction.unsafe"

/**
 * LRG_DESTRUCTION_KEY_UNSAFE_ID:
 *
 * String: the id of the unsafe destructible the agent stands in (with
 * several, the smallest id bytewise); empty when safe.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_UNSAFE_ID "destruction.unsafe-id"

/**
 * LRG_DESTRUCTION_KEY_PATH_CHANGED:
 *
 * Bool: %TRUE once a destructible crossing the straight line from the
 * agent to its goal (lrg_destruction_sense_set_agent_goal()) changed
 * state: a wall in the way came down, or something on the way was hit.
 * It stays %TRUE until the goal is set again (after re-planning).
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_PATH_CHANGED "destruction.path-changed"

/**
 * LRG_DESTRUCTION_KEY_PATH_CHANGED_ID:
 *
 * String: the id of the last destructible that changed on the agent's
 * way; empty before the first.
 *
 * Since: 0.17
 */
#define LRG_DESTRUCTION_KEY_PATH_CHANGED_ID "destruction.path-changed-id"

/**
 * LrgDestructionSenseEvent:
 * @tick: the destruction world's tick the event was applied at
 * @kind: the event's kind
 * @position: where it happened
 * @energy: its energy in J
 * @source_loudness: its loudness at the source, 0 .. 1
 * @changed: how many destructibles it changed
 *
 * One remembered damage event (lrg_destruction_sense_get_recent()).
 *
 * Since: 0.17
 */
typedef struct
{
	guint64       tick;
	LrgDamageKind kind;
	gdouble       position[3];
	gdouble       energy;
	gdouble       source_loudness;
	guint         changed;
} LrgDestructionSenseEvent;

#define LRG_TYPE_DESTRUCTION_SENSE (lrg_destruction_sense_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructionSense, lrg_destruction_sense, LRG, DESTRUCTION_SENSE, GObject)

/**
 * lrg_destruction_sense_new:
 * @world: the destruction world to listen to
 *
 * Creates a sense bound to @world (it keeps a reference) with a memory
 * of 32 events.
 *
 * Returns: (transfer full): a new #LrgDestructionSense
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionSense *
lrg_destruction_sense_new (LrgDestructionWorld *world);

/**
 * lrg_destruction_sense_get_world:
 * @self: an #LrgDestructionSense
 *
 * Returns: (transfer none): the destruction world it listens to
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_destruction_sense_get_world (LrgDestructionSense *self);

/**
 * lrg_destruction_sense_add_agent:
 * @self: an #LrgDestructionSense
 * @agent_id: the agent's id (any value, unique in this sense)
 * @blackboard: the blackboard its facts are written to (referenced)
 * @hearing_radius: how far it hears in world units (> 0)
 * @error: (nullable): return location for a #GError
 *
 * Registers an agent at the origin, without cover or goal. Agents are
 * served in the order they were added. Nothing is written to
 * @blackboard before the next lrg_destruction_sense_step(). An agent
 * added from a handler of one of the sense's signals is served from the
 * next step on.
 *
 * Returns: %TRUE on success, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE when @agent_id is taken or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for a radius that is not a
 *   finite number above 0
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_add_agent (LrgDestructionSense  *self,
                                 guint64               agent_id,
                                 LrgBlackboard        *blackboard,
                                 gdouble               hearing_radius,
                                 GError              **error);

/**
 * lrg_destruction_sense_remove_agent:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 *
 * Unregisters an agent. Its blackboard keeps the keys already written.
 * Safe to call from a handler of one of the sense's signals: the agent
 * gets no further signals in the running step.
 *
 * Returns: %TRUE when the agent was registered
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_remove_agent (LrgDestructionSense *self,
                                    guint64              agent_id);

/**
 * lrg_destruction_sense_has_agent:
 * @self: an #LrgDestructionSense
 * @agent_id: an agent id
 *
 * Returns: %TRUE when @agent_id is registered
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_has_agent (LrgDestructionSense *self,
                                 guint64              agent_id);

/**
 * lrg_destruction_sense_get_agent_count:
 * @self: an #LrgDestructionSense
 *
 * Returns: the number of registered agents
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_sense_get_agent_count (LrgDestructionSense *self);

/**
 * lrg_destruction_sense_set_agent_position:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 * @position: (array fixed-size=3): where it is now
 *
 * Moves an agent. Call it whenever the agent moved, before the step.
 *
 * Returns: %TRUE on success, %FALSE for an unknown agent or a position
 *   that is not finite
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_set_agent_position (LrgDestructionSense *self,
                                          guint64              agent_id,
                                          const gdouble       *position);

/**
 * lrg_destruction_sense_set_agent_goal:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 * @goal: (array fixed-size=3) (nullable): where it is heading, or %NULL
 *   for nowhere
 *
 * Sets where the agent is going and clears its path-changed fact. With a
 * goal, a state change of any destructible whose bounds (grown by
 * #LrgDestructionSense:path-radius) cross the straight line from the
 * agent to the goal raises %LRG_DESTRUCTION_KEY_PATH_CHANGED.
 *
 * Returns: %TRUE on success, %FALSE for an unknown agent or a goal that
 *   is not finite
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_set_agent_goal (LrgDestructionSense *self,
                                      guint64              agent_id,
                                      const gdouble       *goal);

/**
 * lrg_destruction_sense_set_cover:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 * @destructible_id: (nullable): the id of the destructible the agent
 *   hides behind, or %NULL for no cover
 * @cover_position: (array fixed-size=3) (nullable): where the agent
 *   stands when in that cover (kept for the game; see
 *   lrg_destruction_sense_get_cover())
 *
 * Registers what the agent uses as cover. The next step publishes the
 * cover's state; when that destructible is destroyed (or is not in the
 * world), %LRG_DESTRUCTION_KEY_COVER_LOST becomes %TRUE and
 * #LrgDestructionSense::cover-lost is emitted once.
 *
 * Returns: %TRUE on success, %FALSE for an unknown agent, an empty id
 *   or a position that is not finite
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_set_cover (LrgDestructionSense *self,
                                 guint64              agent_id,
                                 const gchar         *destructible_id,
                                 const gdouble       *cover_position);

/**
 * lrg_destruction_sense_get_cover:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 * @cover_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the registered cover position
 *
 * Returns: (transfer none) (nullable): the id of the agent's cover, or
 *   %NULL without cover (or for an unknown agent)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_destruction_sense_get_cover (LrgDestructionSense *self,
                                 guint64              agent_id,
                                 gdouble             *cover_position);

/**
 * lrg_destruction_sense_get_threat:
 * @self: an #LrgDestructionSense
 * @agent_id: a registered agent
 *
 * Returns: the agent's threat level (0 .. 1), 0 for an unknown agent.
 *   The same value as %LRG_DESTRUCTION_KEY_THREAT after a step
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_sense_get_threat (LrgDestructionSense *self,
                                  guint64              agent_id);

/**
 * lrg_destruction_sense_set_kind_loudness:
 * @self: an #LrgDestructionSense
 * @kind: a damage kind
 * @loudness: how loud that kind is at the reference energy, 0 .. 1
 *
 * Sets a kind's loudness. Defaults: explosion 1, impact 0.6, projectile
 * 0.5, crush 0.3, slice 0.2.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_sense_set_kind_loudness (LrgDestructionSense *self,
                                         LrgDamageKind        kind,
                                         gdouble              loudness);

/**
 * lrg_destruction_sense_get_kind_loudness:
 * @self: an #LrgDestructionSense
 * @kind: a damage kind
 *
 * Returns: the kind's loudness at the reference energy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_sense_get_kind_loudness (LrgDestructionSense *self,
                                         LrgDamageKind        kind);

/**
 * lrg_destruction_sense_loudness:
 * @self: an #LrgDestructionSense
 * @event: a damage event
 * @listener: (array fixed-size=3): where the listener is
 * @hearing_radius: how far the listener hears
 *
 * How loud @event is at @listener, the formula the step uses:
 *
 * |[
 * source   = kind_loudness * min (1, energy / reference_energy)
 * loudness = source * max (0, 1 - distance / hearing_radius)
 * ]|
 *
 * so an event at or past the hearing radius, or one without energy (a
 * pure load), is not heard.
 *
 * Returns: the loudness, 0 .. 1
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_sense_loudness (LrgDestructionSense  *self,
                                const LrgDamageEvent *event,
                                const gdouble        *listener,
                                gdouble               hearing_radius);

/**
 * lrg_destruction_sense_step:
 * @self: an #LrgDestructionSense
 * @dt: the fixed step in seconds (>= 0)
 *
 * One fixed step, to be called after lrg_destruction_world_step():
 * decays every threat, then goes through what was heard since the last
 * step in the order it happened (for each damage event and each state
 * change, the agents in registration order), re-checks which agents
 * stand somewhere unsafe and writes the facts that changed to the
 * blackboards. In a step where nothing happened and no threat is
 * decaying, nothing is allocated and no blackboard is touched.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_sense_step (LrgDestructionSense *self,
                            gdouble              dt);

/**
 * lrg_destruction_sense_get_pending_count:
 * @self: an #LrgDestructionSense
 *
 * Returns: the number of queued observations (damage events and state
 *   changes) the next step will go through
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_sense_get_pending_count (LrgDestructionSense *self);

/**
 * lrg_destruction_sense_get_recent:
 * @self: an #LrgDestructionSense
 * @events: (out caller-allocates) (array length=max_events) (nullable):
 *   where to store the events
 * @max_events: the room in @events
 *
 * Copies the remembered damage events, newest first. The memory is one
 * ring for the whole sense (#LrgDestructionSense:memory-size events);
 * events enter it when a step processes them, heard by anyone or not.
 *
 * Returns: the number of events remembered, which may be more than
 *   @max_events
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_sense_get_recent (LrgDestructionSense      *self,
                                  LrgDestructionSenseEvent *events,
                                  guint                     max_events);

/**
 * lrg_destruction_sense_clear_memory:
 * @self: an #LrgDestructionSense
 *
 * Forgets the remembered events (not the agents' facts).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_sense_clear_memory (LrgDestructionSense *self);

/**
 * lrg_destruction_sense_resync:
 * @self: an #LrgDestructionSense
 *
 * Rebuilds the list of unsafe (damaged or broken) destructibles from
 * the world and marks every agent's cover for a re-check. The sense does
 * this itself when created and when its state is loaded; call it after
 * removing destructibles from the world or loading the world's state
 * without loading the sense's.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_sense_resync (LrgDestructionSense *self);

/**
 * lrg_destruction_sense_line_blocked:
 * @self: an #LrgDestructionSense
 * @from: (array fixed-size=3): one end
 * @to: (array fixed-size=3): the other end
 *
 * Whether matter of a standing destructible is between two points: the
 * straight segment is marched through the matter of every destructible
 * of the world that is not destroyed (lrg_breach_planner_trace() with
 * radius 0, which asks lrg_destructible_segment_blocked()). A line
 * through a hole blown in a wall is not blocked, although the wall still
 * stands round it. A destructible that does not implement the occupancy
 * query blocks with its whole bounds box.
 *
 * Returns: %TRUE when matter of at least one lies in between
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_sense_line_blocked (LrgDestructionSense *self,
                                    const gdouble       *from,
                                    const gdouble       *to);

/**
 * lrg_destruction_sense_evaluate_cover:
 * @self: an #LrgDestructionSense
 * @position: (array fixed-size=3): where the agent would stand
 * @threat_position: (array fixed-size=3): where the danger is
 * @cover_id: (out) (transfer none) (optional) (nullable): the id of the
 *   nearest destructible to @position that blocks the line, or %NULL
 * @error: (nullable): return location for a #GError
 *
 * Scores a position as cover from a threat, without changing anything.
 * The line from @threat_position to @position is traced as in
 * lrg_destruction_sense_line_blocked(); every standing destructible
 * with matter on it adds
 *
 * |[
 * toughness (J/m³) * thickness of its matter on the line (m) * state factor
 * ]|
 *
 * (the energy per m² of hole it takes to punch through it; the state
 * factor is lrg_breach_state_factor()), and the sum is divided by
 * #LrgDestructionSense:cover-reference and capped at 1. So 0 means
 * exposed, 1 means at least as good as the reference (30 cm of intact
 * concrete by default). The thickness is the matter the line really
 * crosses: a position behind a hole in a wall is exposed (0). A
 * destructible without a material blocks the line but adds nothing.
 *
 * Returns: the score 0 .. 1, or -1 with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for positions that are not
 *   finite
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_sense_evaluate_cover (LrgDestructionSense  *self,
                                      const gdouble        *position,
                                      const gdouble        *threat_position,
                                      const gchar         **cover_id,
                                      GError              **error);

G_END_DECLS
