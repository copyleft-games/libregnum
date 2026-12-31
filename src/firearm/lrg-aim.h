/* lrg-aim.h - how somebody holds a gun
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-firearm.h"

G_BEGIN_DECLS

/**
 * LrgAimStance:
 * @LRG_AIM_STANCE_HIP: from the hip, with the arms loose
 * @LRG_AIM_STANCE_STANDING: standing, with the sight before the eye
 * @LRG_AIM_STANCE_KNEELING: on a knee
 * @LRG_AIM_STANCE_PRONE: lying, on the elbows
 * @LRG_AIM_STANCE_REST: the gun lies on something: a wall, sandbags, a bipod
 *
 * How steadily it is held.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_AIM_STANCE_HIP,
	LRG_AIM_STANCE_STANDING,
	LRG_AIM_STANCE_KNEELING,
	LRG_AIM_STANCE_PRONE,
	LRG_AIM_STANCE_REST
} LrgAimStance;

LRG_AVAILABLE_IN_ALL
GType lrg_aim_stance_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIM_STANCE (lrg_aim_stance_get_type ())

typedef struct _LrgAimBody LrgAimBody;

/**
 * LrgAimBody:
 * @mass: kg of who holds it
 * @strength: 1 for somebody in the mean
 * @skill: 0 for somebody who never did it, 1 for one who does it every day
 * @hands: 1 or 2 that hold it now
 * @stance: how
 * @pulse: beats a minute
 * @breath: 0 calm to 1 out of breath
 * @holds_breath: whether they hold it: steadier, for some seconds
 *
 * Who holds it.  lrg_aim_body_init() gives somebody of 80 kg who stands calmly.
 *
 * Since: 0.52
 */
struct _LrgAimBody
{
	gdouble      mass;
	gdouble      strength;
	gdouble      skill;
	guint        hands;
	LrgAimStance stance;
	gdouble      pulse;
	gdouble      breath;
	gboolean     holds_breath;
};

/**
 * lrg_aim_body_init:
 * @body: (out caller-allocates): somebody of 80 kg who stands calmly, with both hands
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_aim_body_init (LrgAimBody *body);

typedef struct _LrgAim LrgAim;

/**
 * LrgAim:
 * @back: m that the gun is pushed back
 * @up: radians that it looks above where it is aimed
 * @left: radians to the left of that
 * @roll: radians about its own axis
 * @back_speed: m/s
 * @up_speed: radians a second
 * @left_speed: radians a second
 * @roll_speed: radians a second
 * @time: s, for what goes on by itself: breath, heart, tremor
 * @beat: 0 to 1 of a heartbeat
 * @held: s that the breath has been held
 * @luck: the state of its dice
 *
 * Where a gun is beside where somebody aims it.  A plain value: copy it, save it.
 *
 * Since: 0.52
 */
struct _LrgAim
{
	gdouble back;
	gdouble up;
	gdouble left;
	gdouble roll;
	gdouble back_speed;
	gdouble up_speed;
	gdouble left_speed;
	gdouble roll_speed;
	gdouble time;
	gdouble beat;
	gdouble held;
	guint64 luck;
};

/**
 * lrg_aim_init:
 * @self: (out caller-allocates): at rest
 * @seed: the same one sways the same way
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_aim_init (LrgAim *self,
                   guint64 seed);

/**
 * lrg_aim_kick:
 * @self: where the gun is
 * @gun: how it lies in the hands
 * @body: who holds it
 * @push: N s backwards, along the barrel: @push of a shot, or the slide as it hits its stop
 *
 * The gun is pushed back and turns about the hands, the faster the higher the barrel lies
 * above them.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_aim_kick (LrgAim                   *self,
                   const LrgFirearmHandling *gun,
                   const LrgAimBody         *body,
                   gdouble                   push);

/**
 * lrg_aim_step:
 * @self: where the gun is
 * @gun: how it lies in the hands
 * @body: who holds it
 * @seconds: how long
 *
 * Arms bring it back, and it sways.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_aim_step (LrgAim                   *self,
                   const LrgFirearmHandling *gun,
                   const LrgAimBody         *body,
                   gdouble                   seconds);

/**
 * lrg_aim_get_sway:
 * @self: where the gun is
 * @gun: how it lies in the hands
 * @body: who holds it
 * @out_up: (out): radians above
 * @out_left: (out): radians to the left
 *
 * What breath, heart and muscles do to it now, without the kick of shots.  Add it to @up and
 * @left.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_aim_get_sway (const LrgAim             *self,
                       const LrgFirearmHandling *gun,
                       const LrgAimBody         *body,
                       gdouble                  *out_up,
                       gdouble                  *out_left);

G_END_DECLS
