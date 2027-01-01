/* lrg-fighter.h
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

#include "../firearm/lrg-aim.h"
#include "../lrg-types.h"
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgFighterDoes:
 * @LRG_FIGHTER_DOES_WAIT: nothing: they stay at their post, or go back to it
 * @LRG_FIGHTER_DOES_WATCH: they look towards something that they have noticed
 * @LRG_FIGHTER_DOES_SEARCH: they go to where somebody was
 * @LRG_FIGHTER_DOES_TRACK: they follow footprints
 * @LRG_FIGHTER_DOES_FIGHT: they shoot, or are about to
 * @LRG_FIGHTER_DOES_HIDE: they get into cover, or stay down in it
 * @LRG_FIGHTER_DOES_RELOAD: they change the magazine
 * @LRG_FIGHTER_DOES_CLEAR: they clear a jam
 * @LRG_FIGHTER_DOES_FLEE: they run from a fire or a grenade
 *
 * What somebody with a gun does.
 *
 * Since: 0.56
 */
typedef enum
{
	LRG_FIGHTER_DOES_WAIT,
	LRG_FIGHTER_DOES_WATCH,
	LRG_FIGHTER_DOES_SEARCH,
	LRG_FIGHTER_DOES_TRACK,
	LRG_FIGHTER_DOES_FIGHT,
	LRG_FIGHTER_DOES_HIDE,
	LRG_FIGHTER_DOES_RELOAD,
	LRG_FIGHTER_DOES_CLEAR,
	LRG_FIGHTER_DOES_FLEE
} LrgFighterDoes;

LRG_AVAILABLE_IN_ALL
GType lrg_fighter_does_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FIGHTER_DOES (lrg_fighter_does_get_type ())

typedef struct _LrgFighterNature LrgFighterNature;

/**
 * LrgFighterNature:
 * @reaction: s from seeing somebody to doing something about it
 * @courage: 0 to 1: how much it takes to keep them down
 * @patience: s that they look for somebody whom they have lost
 * @walk: m/s
 * @run: m/s
 * @range: m from which on they do not shoot
 *
 * What they are like.  Plain numbers, the same for as long as they live.
 *
 * Since: 0.56
 */
struct _LrgFighterNature
{
	gdouble reaction;
	gdouble courage;
	gdouble patience;
	gdouble walk;
	gdouble run;
	gdouble range;
};

/**
 * lrg_fighter_nature_init:
 * @self: (out caller-allocates): a trained adult: 0.4 s, half brave, 25 s, 1.4 and 4.5 m/s, 300 m
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_nature_init (LrgFighterNature *self);

typedef struct _LrgFighterView LrgFighterView;

/**
 * LrgFighterView:
 * @at: (array fixed-size=3): where their feet are, m
 * @post: (array fixed-size=3): where they belong
 * @sees: whether they see somebody whom they fight
 * @foe: (array fixed-size=3): where, the middle of the body
 * @foe_speed: (array fixed-size=3): m/s
 * @hears: whether they have heard, or were told of, somebody whom they do not see
 * @heard: (array fixed-size=3): where that was
 * @misses: bullets that went by in this step, each by how near: 1 at the ear, 0 from 5 m on
 * @hurt: 0 to 1, of their health, in this step
 * @danger: whether something burns or is about to explode beside them
 * @danger_at: (array fixed-size=3): where
 * @rounds: how many the gun has left
 * @jammed: whether it does not work
 * @busy: whether hands still do something to it
 * @steady: whether the gun points to where it should, near enough to hit
 * @covered: whether what is before them stops the bullets of whom they fight
 * @has_cover: whether there is such a place near by
 * @cover: (array fixed-size=3): where
 * @has_print: whether they see a footprint that is not theirs
 * @print: (array fixed-size=3): where to go along that trail
 *
 * All that somebody knows in one step.  Zeroed, it is somebody alone in the dark.
 *
 * Since: 0.56
 */
struct _LrgFighterView
{
	gdouble  at[3];
	gdouble  post[3];
	gboolean sees;
	gdouble  foe[3];
	gdouble  foe_speed[3];
	gboolean hears;
	gdouble  heard[3];
	gdouble  misses;
	gdouble  hurt;
	gboolean danger;
	gdouble  danger_at[3];
	guint    rounds;
	gboolean jammed;
	gboolean busy;
	gboolean steady;
	gboolean covered;
	gboolean has_cover;
	gdouble  cover[3];
	gboolean has_print;
	gdouble  print[3];
};

typedef struct _LrgFighterMind LrgFighterMind;

/**
 * LrgFighterMind:
 * @does: what they do
 * @since: s that they have done so
 * @seen: s that they have seen somebody without a break
 * @knows: whether they know of somebody
 * @last: (array fixed-size=3): where that was last
 * @age: s ago
 * @fear: 0 to 1: how much bullets that went by keep them down
 * @burst: rounds that they still want to fire at once
 * @pause: s until the next ones
 * @left: rounds that the gun had in the step before
 * @down: whether they keep their head down until it is over
 * @luck: the state of their dice
 *
 * What goes on in them.  A plain value: copy it, save it.
 *
 * Since: 0.56
 */
struct _LrgFighterMind
{
	LrgFighterDoes does;
	gdouble        since;
	gdouble        seen;
	gboolean       knows;
	gdouble        last[3];
	gdouble        age;
	gdouble        fear;
	guint          burst;
	gdouble        pause;
	guint          left;
	gboolean       down;
	guint64        luck;
};

typedef struct _LrgFighterOrder LrgFighterOrder;

/**
 * LrgFighterOrder:
 * @goes: whether they want to be somewhere else
 * @goal: (array fixed-size=3): where
 * @pace: m/s
 * @looks: whether there is something to look or aim at
 * @look: (array fixed-size=3): where
 * @aims: whether the gun is up
 * @fires: whether the trigger is pulled
 * @hands: whether hands should do what the gun needs: a magazine, or what clears it
 * @stance: how they stand
 *
 * What they want in this step.
 *
 * Since: 0.56
 */
struct _LrgFighterOrder
{
	gboolean     goes;
	gdouble      goal[3];
	gdouble      pace;
	gboolean     looks;
	gdouble      look[3];
	gboolean     aims;
	gboolean     fires;
	gboolean     hands;
	LrgAimStance stance;
};

/**
 * lrg_fighter_mind_init:
 * @self: (out caller-allocates): somebody who knows of nobody
 * @seed: another one shoots in other bursts
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_mind_init (LrgFighterMind *self,
                            guint64         seed);

/**
 * lrg_fighter_think:
 * @self: an #LrgFighterMind
 * @nature: what they are like
 * @view: what they know
 * @dt: s since the last time
 * @out: (out caller-allocates): what they want
 *
 * One step.  Same mind and same view, same order, on every machine.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_think (LrgFighterMind         *self,
                        const LrgFighterNature *nature,
                        const LrgFighterView   *view,
                        gdouble                 dt,
                        LrgFighterOrder        *out);

G_END_DECLS
