/* lrg-person-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPersonComponent: somebody in a world.  It makes the body of an
 * LrgPerson, animates it with the graph the person names, and adds what no
 * clip has: eyes that look at things and blink, a mouth that speaks a
 * text, faces, hands on a steering wheel, cloth that swings.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-anim-graph.h"
#include "../ecs/lrg-component.h"
#include "../physics/lrg-ragdoll.h"
#include "lrg-person.h"

G_BEGIN_DECLS

/**
 * LrgPersonExpression:
 * @LRG_PERSON_EXPRESSION_NEUTRAL: at ease
 * @LRG_PERSON_EXPRESSION_SMILE: corners of the mouth and cheeks up
 * @LRG_PERSON_EXPRESSION_CONCERN: inner brows up, mouth down
 * @LRG_PERSON_EXPRESSION_SURPRISE: brows and lids up, mouth open
 * @LRG_PERSON_EXPRESSION_FROWN: brows down and together, lids narrow
 *
 * What a face says.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PERSON_EXPRESSION_NEUTRAL,
	LRG_PERSON_EXPRESSION_SMILE,
	LRG_PERSON_EXPRESSION_CONCERN,
	LRG_PERSON_EXPRESSION_SURPRISE,
	LRG_PERSON_EXPRESSION_FROWN
} LrgPersonExpression;

/**
 * lrg_person_expression_get_type:
 *
 * Returns: the #GType of #LrgPersonExpression
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_person_expression_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PERSON_EXPRESSION (lrg_person_expression_get_type ())

#define LRG_TYPE_PERSON_COMPONENT (lrg_person_component_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPersonComponent, lrg_person_component, LRG, PERSON_COMPONENT, LrgComponent)

/**
 * lrg_person_component_new:
 * @path: (nullable) (type filename): a `.person.yaml` file
 *
 * Returns: (transfer full): a new #LrgPersonComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPersonComponent * lrg_person_component_new (const gchar *path);

/**
 * lrg_person_component_get_person:
 * @self: an #LrgPersonComponent
 *
 * Returns: (transfer none) (nullable): who it is, once the file is read
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPerson * lrg_person_component_get_person (LrgPersonComponent *self);

/**
 * lrg_person_component_get_graph:
 * @self: an #LrgPersonComponent
 *
 * The running animation graph.  Of the parameters it has, `speed`
 * (metres a second, forwards), `turn` (radians a second), `seated` and
 * `speaking` are set by the component.
 *
 * Returns: (transfer none) (nullable): the graph
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAnimGraph * lrg_person_component_get_graph (LrgPersonComponent *self);

/**
 * lrg_person_component_perform:
 * @self: an #LrgPersonComponent
 * @action: a trigger of the graph, such as `wave`
 *
 * Asks for a gesture or an action.
 *
 * Returns: whether the graph knows it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_perform (LrgPersonComponent *self,
                                       const gchar        *action);

/**
 * lrg_person_component_speak:
 * @self: an #LrgPersonComponent
 * @text: (nullable): what is said, in any language with Latin letters;
 *   %NULL or empty to be quiet
 * @seconds: how long it takes
 *
 * Moves the mouth as if saying @text: open for vowels, round for o and u,
 * closed for m, b and p.  A cutscene does this for its subtitles when an
 * entity with the name of the speaker is a person.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_person_component_speak (LrgPersonComponent *self,
                                 const gchar        *text,
                                 gfloat              seconds);

/**
 * lrg_person_component_is_speaking:
 * @self: an #LrgPersonComponent
 *
 * Returns: whether a text is being said
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_is_speaking (LrgPersonComponent *self);

/**
 * lrg_person_component_is_seated:
 * @self: an #LrgPersonComponent
 *
 * Returns: whether it has arrived on its #LrgPersonComponent:seat
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_is_seated (LrgPersonComponent *self);

/**
 * lrg_person_component_get_bone_position:
 * @self: an #LrgPersonComponent
 * @bone: the name of a bone
 * @out_position: (out caller-allocates) (array fixed-size=3): its joint in
 *   the world, after everything the component does
 *
 * Returns: %FALSE when there is no such bone or no pose yet
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_get_bone_position (LrgPersonComponent *self,
                                                 const gchar        *bone,
                                                 gfloat             *out_position);

/**
 * LrgPersonSwim:
 * @LRG_PERSON_SWIM_TREAD: upright, hands and feet hold one up
 * @LRG_PERSON_SWIM_CRAWL: arm over arm, legs that beat
 * @LRG_PERSON_SWIM_DIVE: both arms at a time, as under water
 * @LRG_PERSON_SWIM_FLOAT: limbs that hang
 * @LRG_PERSON_SWIM_CLIMB: out of the water: hands on an edge, and a knee over it;
 *   the phase is how high the edge is above the feet, as a part of the height
 *
 * How arms and legs move in water.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_PERSON_SWIM_TREAD,
	LRG_PERSON_SWIM_CRAWL,
	LRG_PERSON_SWIM_DIVE,
	LRG_PERSON_SWIM_FLOAT,
	LRG_PERSON_SWIM_CLIMB
} LrgPersonSwim;

LRG_AVAILABLE_IN_ALL
GType lrg_person_swim_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PERSON_SWIM (lrg_person_swim_get_type ())

/**
 * lrg_person_component_set_swim:
 * @self: an #LrgPersonComponent
 * @style: how
 * @phase: where in the stroke, 0 to 1
 * @share: 0 on land, 1 swimming, between them on the way
 *
 * Arms and legs swim instead of what the animation has for them.  How the body
 * lies is the entity's turn: up is where the head points, x where the chest
 * looks.  #LrgSwimmerComponent beside it does all of this.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_person_component_set_swim (LrgPersonComponent *self,
                                    LrgPersonSwim       style,
                                    gfloat              phase,
                                    gfloat              share);

/**
 * lrg_person_component_reach:
 * @self: an #LrgPersonComponent
 * @limb: a limb of the rig: "hand.L"
 * @position: (nullable) (array fixed-size=3): where the palm goes, in the world; %NULL
 *   lets it go back to what the animation has for it
 * @seconds: how long it takes to get there, or back
 *
 * Sends a hand somewhere, as far as the arm is long.  Say it again when the place moves.
 *
 * Returns: %FALSE when there is no such limb, or no body yet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_reach (LrgPersonComponent *self,
                                     const gchar        *limb,
                                     const gfloat       *position,
                                     gfloat              seconds);

/**
 * lrg_person_component_lay_hand:
 * @self: an #LrgPersonComponent
 * @limb: a hand of the rig: "hand.L"
 * @position: (array fixed-size=3): where the palm goes, in the world
 * @toward: (array fixed-size=3): which way the palm looks, in the world: into what it is
 *   laid on
 * @seconds: how long it takes to get there
 *
 * Like lrg_person_component_reach(), and the hand is turned: on a wall, a table or a wound
 * its palm lies flat, and the fingers go on past it.  lrg_person_component_reach() with
 * %NULL lets it go.
 *
 * Returns: %FALSE when there is no such limb, or no body yet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_component_lay_hand (LrgPersonComponent *self,
                                        const gchar        *limb,
                                        const gfloat       *position,
                                        const gfloat       *toward,
                                        gfloat              seconds);

/**
 * lrg_person_component_get_ragdoll:
 * @self: an #LrgPersonComponent
 *
 * Returns: (transfer none) (nullable): the body in physics, while
 *   #LrgPersonComponent:strength is below 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgRagdoll * lrg_person_component_get_ragdoll (LrgPersonComponent *self);

G_END_DECLS
