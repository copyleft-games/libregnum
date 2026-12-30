/* lrg-machine-operator-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMachineOperatorComponent: `machine-operator3d` in levels.
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgMachineJob:
 * @LRG_MACHINE_JOB_REST: lets go of the levers, so that all of it stands still
 * @LRG_MACHINE_JOB_PUSH: pushes earth with its blade from one place to another, back and
 *   forth, a little deeper each time
 * @LRG_MACHINE_JOB_DIG: digs with its bucket at one place and empties it at another
 * @LRG_MACHINE_JOB_FILL: pushes earth with its blade from one place into a hole at another,
 *   until that is full
 *
 * What an operator does.
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_MACHINE_JOB_REST,
	LRG_MACHINE_JOB_PUSH,
	LRG_MACHINE_JOB_DIG,
	LRG_MACHINE_JOB_FILL
} LrgMachineJob;

LRG_AVAILABLE_IN_ALL
GType lrg_machine_job_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MACHINE_JOB (lrg_machine_job_get_type ())

/**
 * LrgMachineWork:
 * @LRG_MACHINE_WORK_RESTS: it has nothing to do
 * @LRG_MACHINE_WORK_CUTS: the blade or the teeth go through the ground
 * @LRG_MACHINE_WORK_LIFTS: they come up with what they have
 * @LRG_MACHINE_WORK_CARRIES: a full bucket swings to where it is emptied
 * @LRG_MACHINE_WORK_EMPTIES: the bucket is turned over
 * @LRG_MACHINE_WORK_RETURNS: back to where it cuts
 * @LRG_MACHINE_WORK_DONE: it is as deep as it was to be
 * @LRG_MACHINE_WORK_CANNOT: this machine cannot do that, or not there
 *
 * What it does right now.
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_MACHINE_WORK_RESTS,
	LRG_MACHINE_WORK_CUTS,
	LRG_MACHINE_WORK_LIFTS,
	LRG_MACHINE_WORK_CARRIES,
	LRG_MACHINE_WORK_EMPTIES,
	LRG_MACHINE_WORK_RETURNS,
	LRG_MACHINE_WORK_DONE,
	LRG_MACHINE_WORK_CANNOT
} LrgMachineWork;

LRG_AVAILABLE_IN_ALL
GType lrg_machine_work_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MACHINE_WORK (lrg_machine_work_get_type ())

#define LRG_TYPE_MACHINE_OPERATOR_COMPONENT (lrg_machine_operator_component_get_type ())

/**
 * LrgMachineOperatorComponent:
 *
 * `machine-operator3d` in levels, beside the `track-drive3d` of a machine: somebody who works
 * its levers. It finds the hinges, cylinders and the `ground-tool3d` of the machine by itself:
 * a blade on one hinge, or a bucket on a swing, a boom and a stick. It moves nothing but
 * levers, so a weak pump, a leak or hard soil show.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMachineOperatorComponent, lrg_machine_operator_component, LRG, MACHINE_OPERATOR_COMPONENT, LrgComponent)

/**
 * lrg_machine_operator_component_new:
 *
 * Returns: (transfer full): a new #LrgMachineOperatorComponent
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMachineOperatorComponent * lrg_machine_operator_component_new (void);

/**
 * lrg_machine_operator_component_reach:
 * @self: an #LrgMachineOperatorComponent on a machine with a bucket
 * @x: m, where the teeth are to go, in the level
 * @y: m
 * @z: m
 * @tilt: rad that the bucket is turned open; less than 0: curled in. 0: as it was modelled
 *
 * Moves the levers for the next step towards that place. For one's own ways of digging; the
 * job has to be %LRG_MACHINE_JOB_REST, which leaves the levers to whoever calls this.
 *
 * Returns: m that the teeth are away from there; less than 0 when they cannot get there, or
 *   there is no bucket
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_machine_operator_component_reach (LrgMachineOperatorComponent *self,
                                              gdouble                      x,
                                              gdouble                      y,
                                              gdouble                      z,
                                              gdouble                      tilt);

G_END_DECLS
