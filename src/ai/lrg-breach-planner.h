/* lrg-breach-planner.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Breach planning: should an agent walk round an obstacle or go through
 * it, and where is it cheapest to go through? Pure functions over an
 * #LrgDestructionWorld: they trace a corridor from a start to a goal,
 * list the standing destructibles whose matter it crosses, estimate for each the
 * damage it takes to open a hole (material toughness for the plug of
 * wall in the way, against what one hit of the attacker's weapon does to
 * that material) and turn that into seconds. Nothing here keeps state,
 * reads a clock or draws random numbers: the same world and arguments
 * always give the same plan.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-world.h"

G_BEGIN_DECLS

/**
 * LRG_BREACH_MAX_OBSTACLES:
 *
 * The most obstacles one route may cross. A route that crosses more is
 * treated as impassable (nobody tunnels through seventeen walls).
 *
 * Since: 0.17
 */
#define LRG_BREACH_MAX_OBSTACLES (16)

/**
 * LRG_BREACH_STATE_FACTOR_DAMAGED:
 *
 * The share of its full toughness a destructible in
 * %LRG_DESTRUCTIBLE_STATE_DAMAGED is assumed to have left. The
 * #LrgDestructible interface only reports the coarse state, not the
 * remaining health, so estimates use one fixed share per state: 1 for
 * intact, this for damaged, %LRG_BREACH_STATE_FACTOR_BROKEN for broken
 * and 0 for destroyed.
 *
 * Since: 0.17
 */
#define LRG_BREACH_STATE_FACTOR_DAMAGED (0.75)

/**
 * LRG_BREACH_STATE_FACTOR_BROKEN:
 *
 * The share of its full toughness a destructible in
 * %LRG_DESTRUCTIBLE_STATE_BROKEN is assumed to have left (see
 * %LRG_BREACH_STATE_FACTOR_DAMAGED).
 *
 * Since: 0.17
 */
#define LRG_BREACH_STATE_FACTOR_BROKEN (0.5)

/**
 * LrgBreachDecision:
 * @LRG_BREACH_DECISION_CLEAR: nothing stands in the straight corridor:
 *   walk
 * @LRG_BREACH_DECISION_GO_AROUND: the walking path round the obstacles
 *   takes no longer than the cheapest breach: walk it
 * @LRG_BREACH_DECISION_BREACH: going through is quicker (or the only
 *   way): the plan names the obstacle, the point and the hits
 * @LRG_BREACH_DECISION_IMPOSSIBLE: there is no walking path and the
 *   weapon cannot open any route
 *
 * What a #LrgBreachPlan tells the agent to do.
 *
 * Since: 0.17
 */
typedef enum
{
	LRG_BREACH_DECISION_CLEAR,
	LRG_BREACH_DECISION_GO_AROUND,
	LRG_BREACH_DECISION_BREACH,
	LRG_BREACH_DECISION_IMPOSSIBLE
} LrgBreachDecision;

/**
 * LrgBreachAttacker:
 * @kind: the geometry of one hit (a blast charge, a shot, a blow)
 * @type: what does the damage (scaled per material)
 * @falloff: how a hit's energy falls off inside @radius
 * @energy: the energy of one hit in J (> 0)
 * @impulse: the momentum in N·s one hit hands to loose pieces (>= 0)
 * @radius: the reach of one hit in m (> 0); also the radius of the hole
 *   the planner wants opened
 * @hits_per_second: how often the attacker can hit (> 0)
 * @walk_speed: the attacker's walking speed in m/s (> 0)
 * @corridor_radius: half the width of the corridor the attacker needs to
 *   walk through, in m (>= 0); obstacles within it count as crossed
 * @detour: how far to the side of the straight line the planner may look
 *   for a weaker place to go through, in m (>= 0; 0 = only the straight
 *   line)
 * @instigator: the id stamped on the damage events (0 = unknown)
 *
 * What an attacker can do to a wall and how fast it walks. A plain boxed
 * struct; fill it on the stack or with lrg_breach_attacker_new().
 *
 * Since: 0.17
 */
typedef struct
{
	LrgDamageKind    kind;
	LrgDamageType    type;
	LrgDamageFalloff falloff;
	gdouble          energy;
	gdouble          impulse;
	gdouble          radius;
	gdouble          hits_per_second;
	gdouble          walk_speed;
	gdouble          corridor_radius;
	gdouble          detour;
	guint64          instigator;
} LrgBreachAttacker;

#define LRG_TYPE_BREACH_ATTACKER (lrg_breach_attacker_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_breach_attacker_get_type (void) G_GNUC_CONST;

/**
 * lrg_breach_attacker_new:
 * @kind: the geometry of one hit
 * @type: the damage type
 * @energy: the energy of one hit in J
 * @radius: the reach of one hit in m
 * @hits_per_second: the rate of fire
 *
 * Creates an attacker with the falloff the event constructors use for
 * @kind (quadratic for an impact, inverse square for an explosion,
 * constant otherwise), the impulse a 1 kg piece gets from @energy for
 * an explosion (0 otherwise), a walking speed of 1.4 m/s, a corridor
 * radius of 0.4 m and no detour.
 *
 * Returns: (transfer full): a new attacker; free with
 *   lrg_breach_attacker_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBreachAttacker *
lrg_breach_attacker_new (LrgDamageKind kind,
                         LrgDamageType type,
                         gdouble       energy,
                         gdouble       radius,
                         gdouble       hits_per_second);

/**
 * lrg_breach_attacker_copy:
 * @self: an attacker
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBreachAttacker *
lrg_breach_attacker_copy (const LrgBreachAttacker *self);

/**
 * lrg_breach_attacker_free:
 * @self: (nullable): an attacker
 *
 * Frees an attacker.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_breach_attacker_free (LrgBreachAttacker *self);

/**
 * lrg_breach_attacker_validate:
 * @self: an attacker
 * @error: (nullable): return location for a #GError
 *
 * Checks every field: known enums, finite numbers, energy, radius, rate
 * and walking speed above 0, the rest not negative.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT naming the field
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_breach_attacker_validate (const LrgBreachAttacker  *self,
                              GError                  **error);

/**
 * LrgBreachCrossing:
 * @destructible: the standing destructible crossed (borrowed)
 * @point: where the centre line enters its matter (for a graze inside
 *   the corridor radius: the point of its box nearest to where the
 *   corridor first meets matter)
 * @direction: the unit travel direction there
 * @distance: the distance in m from the start of the segment to @point
 * @thickness: how much of its matter lies in the way, in m, measured
 *   along the centre line with holes left out (for a graze: the matter
 *   in the corridor averaged over its width; for a destructible without
 *   the occupancy query: its box's thinnest side)
 *
 * One obstacle on a traced segment. Filled by lrg_breach_planner_trace();
 * the destructible is borrowed and only valid while the world keeps it.
 *
 * Since: 0.17
 */
typedef struct
{
	LrgDestructible *destructible;
	gdouble          point[3];
	gdouble          direction[3];
	gdouble          distance;
	gdouble          thickness;
} LrgBreachCrossing;

/**
 * LrgBreachCandidate:
 * @obstacle_id: the destructible's id
 * @point: where its route enters it: the place to hit
 * @direction: the unit travel direction through it
 * @thickness: how much of it is in the way in m
 * @on_direct_line: %TRUE when the straight line from start to goal
 *   crosses it
 * @passable: %TRUE when the weapon can open it (and every other obstacle
 *   on its route)
 * @energy_needed: the effective damage in J that opens the hole (the
 *   toughness of the plug of material in the way, scaled by the state
 *   factor); 0 when it has no material
 * @damage_per_hit: the effective damage in J one hit does to its
 *   material (0 = the weapon cannot mark it)
 * @hits: hits to open it (0 when impassable)
 * @time: seconds of hitting to open it
 * @route_obstacles: obstacles on the route through it (itself included)
 * @route_hits: hits for every obstacle on that route
 * @route_time: seconds for the whole route start -> this obstacle ->
 *   goal, walking and hitting; -1 when impassable
 *
 * One place the attacker could go through, with what it costs. Returned
 * by lrg_breach_planner_candidates() for debug overlays.
 *
 * Since: 0.17
 */
typedef struct
{
	gchar    *obstacle_id;
	gdouble   point[3];
	gdouble   direction[3];
	gdouble   thickness;
	gboolean  on_direct_line;
	gboolean  passable;
	gdouble   energy_needed;
	gdouble   damage_per_hit;
	guint     hits;
	gdouble   time;
	guint     route_obstacles;
	guint     route_hits;
	gdouble   route_time;
} LrgBreachCandidate;

#define LRG_TYPE_BREACH_CANDIDATE (lrg_breach_candidate_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_breach_candidate_get_type (void) G_GNUC_CONST;

/**
 * lrg_breach_candidate_copy:
 * @self: a candidate
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBreachCandidate *
lrg_breach_candidate_copy (const LrgBreachCandidate *self);

/**
 * lrg_breach_candidate_free:
 * @self: (nullable): a candidate
 *
 * Frees a candidate.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_breach_candidate_free (LrgBreachCandidate *self);

/**
 * LrgBreachPlan:
 * @decision: what to do
 * @obstacle_id: (nullable): the id of the obstacle to open first (the
 *   first one the quickest route meets); set whenever some route can be
 *   opened, also when walking round won; %NULL otherwise
 * @point: where to hit that obstacle
 * @direction: the unit travel direction through it (the direction a shot
 *   flies)
 * @via: the point the chosen route passes through after @point: the
 *   middle of the obstacle for a detour, the goal for the straight line
 * @thickness: how much of that obstacle is in the way in m
 * @plug_volume: the volume in m³ (area in m² for a 2D obstacle) the
 *   estimate wants removed: the hole of the weapon's radius through
 *   @thickness, at most the obstacle's whole box
 * @energy_needed: the effective damage in J that opens it
 * @damage_per_hit: the effective damage in J of one hit
 * @hits: hits to open that obstacle
 * @route_obstacles: obstacles on the chosen route
 * @total_hits: hits for all of them
 * @breach_time: seconds for the chosen route, walking and hitting; -1
 *   when no route can be opened
 * @around_time: seconds to walk round (the given path length at the
 *   walking speed); -1 when there is no path
 * @straight_length: the straight distance from start to goal in m
 *
 * The planner's answer. A boxed struct; free with
 * lrg_breach_plan_free().
 *
 * Since: 0.17
 */
typedef struct
{
	LrgBreachDecision decision;
	gchar            *obstacle_id;
	gdouble           point[3];
	gdouble           direction[3];
	gdouble           via[3];
	gdouble           thickness;
	gdouble           plug_volume;
	gdouble           energy_needed;
	gdouble           damage_per_hit;
	guint             hits;
	guint             route_obstacles;
	guint             total_hits;
	gdouble           breach_time;
	gdouble           around_time;
	gdouble           straight_length;
} LrgBreachPlan;

#define LRG_TYPE_BREACH_PLAN (lrg_breach_plan_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_breach_plan_get_type (void) G_GNUC_CONST;

/**
 * lrg_breach_plan_copy:
 * @self: a plan
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBreachPlan *
lrg_breach_plan_copy (const LrgBreachPlan *self);

/**
 * lrg_breach_plan_free:
 * @self: (nullable): a plan
 *
 * Frees a plan.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_breach_plan_free (LrgBreachPlan *self);

/**
 * lrg_breach_plan_make_event:
 * @self: a plan whose decision is %LRG_BREACH_DECISION_BREACH
 * @attacker: the attacker the plan was made for
 * @shot: the number of this hit (0 for the first); it only seeds the
 *   event, so every hit fractures differently but reproducibly
 * @event: (out caller-allocates): the damage event of one hit
 *
 * Builds the event the planner costed: the attacker's kind, type,
 * falloff, energy, impulse and radius at the plan's point, aimed along
 * its direction. A projectile starts one radius plus 0.25 m in front of
 * the point and flies through the obstacle's thickness and as far
 * beyond; every other kind sits on the point. Queue it with
 * lrg_destruction_world_queue_damage().
 *
 * Returns: %TRUE when @event was filled, %FALSE when the plan is not a
 *   breach or the attacker is invalid
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_breach_plan_make_event (const LrgBreachPlan     *self,
                            const LrgBreachAttacker *attacker,
                            guint                    shot,
                            LrgDamageEvent          *event);

/**
 * lrg_breach_state_factor:
 * @state: a destructible's coarse state
 *
 * The share of its toughness a destructible in @state is assumed to have
 * left: 1 intact, %LRG_BREACH_STATE_FACTOR_DAMAGED damaged,
 * %LRG_BREACH_STATE_FACTOR_BROKEN broken, 0 destroyed.
 *
 * Returns: the factor (0 .. 1)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_breach_state_factor (LrgDestructibleState state);

/**
 * lrg_breach_planner_trace:
 * @world: the destruction world
 * @from: (array fixed-size=3): the start of the segment
 * @to: (array fixed-size=3): its end
 * @radius: half the corridor's width in m (0 = a line of sight)
 * @crossings: (out caller-allocates) (array length=max_crossings) (nullable):
 *   where to store the obstacles
 * @max_crossings: the room in @crossings
 *
 * Lists the standing destructibles a corridor crosses, nearest first
 * (ties in registration order). What is tested, exactly: the segment
 * against each destructible's matter, by
 * lrg_destructible_segment_blocked() with @radius (a march over
 * lrg_destructible_get_occupancy(); a 2D destructible is tested in XY
 * only), for destructibles whose state is not
 * %LRG_DESTRUCTIBLE_STATE_DESTROYED. A wall with a hole in it does not
 * block a corridor that fits through the hole, although its bounds still
 * span it; the crossing's thickness is the matter on the centre line
 * (lrg_destructible_segment_matter() with radius 0), holes left out. A
 * destructible that does not implement the occupancy query is its bounds
 * box (lrg_destructible_get_bounds(), grown by @radius on every side)
 * and blocks until that box no longer reaches the corridor or it is
 * destroyed.
 *
 * Returns: the number of obstacles crossed, which may be more than
 *   @max_crossings (only the nearest @max_crossings are stored)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_breach_planner_trace (LrgDestructionWorld *world,
                          const gdouble       *from,
                          const gdouble       *to,
                          gdouble              radius,
                          LrgBreachCrossing   *crossings,
                          guint                max_crossings);

/**
 * lrg_breach_planner_candidates:
 * @world: the destruction world
 * @start: (array fixed-size=3): where the attacker is
 * @goal: (array fixed-size=3): where it wants to be
 * @attacker: what it can do
 * @error: (nullable): return location for a #GError
 *
 * Every standing obstacle the attacker could go through: those the
 * straight corridor crosses and those within the attacker's detour of
 * it, each with the cost of the route start -> its middle -> goal.
 *
 * Returns: (transfer full) (element-type LrgBreachCandidate) (nullable):
 *   the candidates in registration order, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *
lrg_breach_planner_candidates (LrgDestructionWorld      *world,
                               const gdouble            *start,
                               const gdouble            *goal,
                               const LrgBreachAttacker  *attacker,
                               GError                  **error);

/**
 * lrg_breach_planner_plan:
 * @world: the destruction world
 * @start: (array fixed-size=3): where the attacker is
 * @goal: (array fixed-size=3): where it wants to be
 * @attacker: what it can do
 * @around_length: the length in m of the walking path round the
 *   obstacles (the caller's pathfinder result), or a negative (or
 *   infinite) number when there is none
 * @error: (nullable): return location for a #GError
 *
 * Chooses between walking round and going through. Routes considered:
 * the straight line, and start -> middle of an obstacle -> goal for
 * every standing obstacle within the attacker's detour. A route's time
 * is its length at the walking speed plus, for each obstacle on it, the
 * hits it takes at the rate of fire. The quickest route that can be
 * opened wins (the straight line on ties, then registration order);
 * walking round wins when it takes no longer.
 *
 * How hits are found. In general: the toughness of the plug of matter in
 * the way (the hole of the weapon's radius through the crossed
 * thickness) against the effective damage of one hit at the surface,
 * rounded up; exact for an obstacle that is one piece the hole covers.
 * A prepared #LrgDestructibleMesh is counted instead: every standing
 * chunk whose box reaches the attacker's corridor through the wall needs
 * its remaining health divided by what one hit does to it (the mesh's
 * own rule: the event's energy at the chunk's nearest point), and the
 * wall needs the most any of them needs. Against such a wall the hits it
 * really takes to open the corridor are never more than the plan and at
 * least half of it (chunks that lose their support fall unhit); for it
 * @energy_needed is the health those chunks have left and
 * @damage_per_hit what the first hit takes off them.
 *
 * Returns: (transfer full) (nullable): the plan, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBreachPlan *
lrg_breach_planner_plan (LrgDestructionWorld      *world,
                         const gdouble            *start,
                         const gdouble            *goal,
                         const LrgBreachAttacker  *attacker,
                         gdouble                   around_length,
                         GError                  **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBreachAttacker, lrg_breach_attacker_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBreachCandidate, lrg_breach_candidate_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBreachPlan, lrg_breach_plan_free)

G_END_DECLS
