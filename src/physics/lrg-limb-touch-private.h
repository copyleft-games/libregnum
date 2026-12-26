/* lrg-limb-touch-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two limbs of one body that press on each other as flesh does.  Not installed.
 */

#pragma once

#include "lrg-contact-solver.h"

G_BEGIN_DECLS

/* A push along one line at one place, on both bodies as much: a spring and a brake that never
 * pull.  Solved with contacts and joints, so a stiff one is stable at any step, and what one
 * limb gets the other loses, momentum and spin. */
#define LRG_TYPE_LIMB_TOUCH (_lrg_limb_touch_get_type ())
G_DECLARE_FINAL_TYPE (LrgLimbTouch, _lrg_limb_touch, LRG, LIMB_TOUCH, LrgPhysicsConstraint)

struct _LrgLimbTouch
{
	LrgPhysicsConstraint parent_instance;

	/* what there is */
	gfloat depth;           /* m the first is in the second; not above 0: nothing happens */
	gfloat point[3];
	gfloat normal[3];       /* the way the first is pushed */
	gfloat stiffness;       /* N/m */
	gfloat damping;         /* N s/m */

	/* what came of it */
	gfloat force;           /* N in the last step */

	/* while a step is solved */
	gfloat mass;
	gfloat soft;
	gfloat bias;
	gfloat impulse;
};

G_GNUC_INTERNAL LrgLimbTouch * _lrg_limb_touch_new (guint body_a,
                                                    guint body_b);

G_END_DECLS
