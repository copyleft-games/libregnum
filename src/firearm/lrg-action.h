/* lrg-action.h - what moves in a gun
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
#include "lrg-cartridge.h"

G_BEGIN_DECLS

/**
 * LrgActionKind:
 * @LRG_ACTION_KIND_BLOWBACK: the case pushes the bolt back, and only its weight holds it
 * @LRG_ACTION_KIND_RECOIL: barrel and slide go back together a little way, then the barrel
 *   lets go
 * @LRG_ACTION_KIND_GAS: gas from a hole in the barrel throws the bolt back
 * @LRG_ACTION_KIND_BOLT: a bolt that a hand turns, pulls and pushes
 * @LRG_ACTION_KIND_PUMP: a hand under the barrel pulls it back and pushes it forward
 * @LRG_ACTION_KIND_REVOLVER: a drum with chambers that turns
 *
 * What brings the next cartridge.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_ACTION_KIND_BLOWBACK,
	LRG_ACTION_KIND_RECOIL,
	LRG_ACTION_KIND_GAS,
	LRG_ACTION_KIND_BOLT,
	LRG_ACTION_KIND_PUMP,
	LRG_ACTION_KIND_REVOLVER
} LrgActionKind;

LRG_AVAILABLE_IN_ALL
GType lrg_action_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACTION_KIND (lrg_action_kind_get_type ())

/**
 * LrgActionJam:
 * @LRG_ACTION_JAM_NONE: it works
 * @LRG_ACTION_JAM_NO_FIRE: the primer was struck and nothing came
 * @LRG_ACTION_JAM_SQUIB: the bullet is still in the barrel
 * @LRG_ACTION_JAM_STOVEPIPE: the empty case stands in the port, held by the slide
 * @LRG_ACTION_JAM_FEED: the slide has stopped with a cartridge half way in
 * @LRG_ACTION_JAM_DOUBLE_FEED: an empty case is in the chamber and a cartridge behind it
 * @LRG_ACTION_JAM_STUCK_CASE: the empty case did not come out
 * @LRG_ACTION_JAM_NOT_CLOSED: the last millimetres are missing, and it does not fire
 *
 * What keeps it from firing.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_ACTION_JAM_NONE,
	LRG_ACTION_JAM_NO_FIRE,
	LRG_ACTION_JAM_SQUIB,
	LRG_ACTION_JAM_STOVEPIPE,
	LRG_ACTION_JAM_FEED,
	LRG_ACTION_JAM_DOUBLE_FEED,
	LRG_ACTION_JAM_STUCK_CASE,
	LRG_ACTION_JAM_NOT_CLOSED
} LrgActionJam;

LRG_AVAILABLE_IN_ALL
GType lrg_action_jam_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACTION_JAM (lrg_action_jam_get_type ())

/**
 * LrgActionHand:
 * @LRG_ACTION_HAND_NONE: none
 * @LRG_ACTION_HAND_RACK: pulls slide, bolt or pump all the way back and lets go, or pushes
 *   it forward again
 * @LRG_ACTION_HAND_TAP: hits the magazine from below
 * @LRG_ACTION_HAND_PUSH: pushes the slide the last bit forward
 * @LRG_ACTION_HAND_DROP: takes the magazine, or the belt, out
 * @LRG_ACTION_HAND_INSERT: puts a full one in
 * @LRG_ACTION_HAND_RELEASE: lets a slide go that is held open
 * @LRG_ACTION_HAND_POUND: hits the butt on the ground while it pulls: for a case that sticks
 * @LRG_ACTION_HAND_ROD: pushes a rod through the barrel
 *
 * What hands do to it.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_ACTION_HAND_NONE,
	LRG_ACTION_HAND_RACK,
	LRG_ACTION_HAND_TAP,
	LRG_ACTION_HAND_PUSH,
	LRG_ACTION_HAND_DROP,
	LRG_ACTION_HAND_INSERT,
	LRG_ACTION_HAND_RELEASE,
	LRG_ACTION_HAND_POUND,
	LRG_ACTION_HAND_ROD
} LrgActionHand;

LRG_AVAILABLE_IN_ALL
GType lrg_action_hand_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACTION_HAND (lrg_action_hand_get_type ())

/**
 * LrgActionEvent:
 * @LRG_ACTION_EVENT_CLICK: the hammer fell on nothing, or on a primer that did not light
 * @LRG_ACTION_EVENT_FIRED: a shot: lrg_action_get_shot()
 * @LRG_ACTION_EVENT_UNLOCKED: the barrel is open
 * @LRG_ACTION_EVENT_EXTRACTED: the case has left the chamber
 * @LRG_ACTION_EVENT_EJECTED: it, or a cartridge, is thrown out
 * @LRG_ACTION_EVENT_BACK: the slide has hit its stop behind
 * @LRG_ACTION_EVENT_FED: a cartridge has left the magazine
 * @LRG_ACTION_EVENT_CLOSED: it is closed and locked
 * @LRG_ACTION_EVENT_HELD_OPEN: the magazine is empty, and it stays open
 * @LRG_ACTION_EVENT_JAMMED: it has stopped where it should not
 * @LRG_ACTION_EVENT_HAND: hands are done with what they were told
 * @LRG_ACTION_EVENT_LINK: a link of the belt has fallen out of the feed tray (Since: 0.55)
 *
 * What happened in a step.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_ACTION_EVENT_CLICK     = 1 << 0,
	LRG_ACTION_EVENT_FIRED     = 1 << 1,
	LRG_ACTION_EVENT_UNLOCKED  = 1 << 2,
	LRG_ACTION_EVENT_EXTRACTED = 1 << 3,
	LRG_ACTION_EVENT_EJECTED   = 1 << 4,
	LRG_ACTION_EVENT_BACK      = 1 << 5,
	LRG_ACTION_EVENT_FED       = 1 << 6,
	LRG_ACTION_EVENT_CLOSED    = 1 << 7,
	LRG_ACTION_EVENT_HELD_OPEN = 1 << 8,
	LRG_ACTION_EVENT_JAMMED    = 1 << 9,
	LRG_ACTION_EVENT_HAND      = 1 << 10,
	LRG_ACTION_EVENT_LINK      = 1 << 11
} LrgActionEvent;

LRG_AVAILABLE_IN_ALL
GType lrg_action_event_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ACTION_EVENT (lrg_action_event_get_type ())

typedef struct _LrgActionSpec LrgActionSpec;

/**
 * LrgActionSpec:
 * @kind: how it works
 * @barrel: m from the breech face to the muzzle
 * @moving: kg of slide or bolt with its carrier
 * @along: kg of a barrel that goes back with it
 * @locked: m that they go together
 * @travel: m that the slide goes at the most
 * @ejects: m back at which the case is thrown out
 * @feeds: m back from which on the slide is behind the next cartridge
 * @spring: N/m of the recoil spring
 * @preload: N that it pushes with while it is closed
 * @rubs: N of friction, clean and oiled
 * @port: m from the breech face to the gas port
 * @piston: m² that the gas pushes on, with how freely it gets there
 * @strips: N that it takes to push a cartridge out of the magazine and up the ramp
 * @closes: J that it takes to snap the extractor over the rim and lock
 * @holds: N that the extractor holds a rim with
 * @hammer: J that strikes the primer
 * @falls: s from the trigger to the primer
 * @capacity: cartridges in the magazine or the drum
 * @holds_open: whether it stays open after the last one
 * @full_auto: whether it goes on firing while the trigger is held
 * @hand: s for a hand to work it once
 * @gap: m² between drum and barrel
 * @open_bolt: whether the bolt waits at the back: the trigger lets it go, and it fires as
 *   soon as it has closed (Since: 0.55)
 * @belt: whether cartridges hang in a belt that the bolt pulls on, one for each time that it
 *   goes back; @capacity is how many a new one has (Since: 0.55)
 * @pulls: N that the belt hangs with (Since: 0.55)
 *
 * The parts of a gun by their weights, ways and forces.
 *
 * Since: 0.52
 */
struct _LrgActionSpec
{
	LrgActionKind kind;
	gdouble       barrel;
	gdouble       moving;
	gdouble       along;
	gdouble       locked;
	gdouble       travel;
	gdouble       ejects;
	gdouble       feeds;
	gdouble       spring;
	gdouble       preload;
	gdouble       rubs;
	gdouble       port;
	gdouble       piston;
	gdouble       strips;
	gdouble       closes;
	gdouble       holds;
	gdouble       hammer;
	gdouble       falls;
	guint         capacity;
	gboolean      holds_open;
	gboolean      full_auto;
	gdouble       hand;
	gdouble       gap;
	gboolean      open_bolt;
	gboolean      belt;
	gdouble       pulls;
};

/**
 * lrg_action_spec_init:
 * @spec: (out caller-allocates): an action
 * @kind: which; one that fits a common gun of that kind
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_spec_init (LrgActionSpec *spec,
                           LrgActionKind  kind);

/**
 * lrg_action_spec_check:
 * @spec: an action
 * @error: return location for an error
 *
 * Returns: whether there can be such a one (%LRG_FIREARM_ERROR_SPEC)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_action_spec_check (const LrgActionSpec  *spec,
                                GError              **error);

typedef struct _LrgActionState LrgActionState;

/**
 * LrgActionState:
 * @drag: N more that everything rubs with: dirt, sand, no oil
 * @sticks: N that a case sticks in the chamber with
 * @bore: Pa more that a bullet rubs with
 * @block: kg of water or sand in the barrel
 * @wall: K of the inside of the barrel
 * @spring: 1 for a new recoil spring, less for a tired one
 * @extractor: 1 for a new one, less for one that is worn
 * @lips: 1 for a good magazine; one that is bent holds cartridges too tightly, and they come
 *   up late
 * @primer: J that a primer needs to light
 *
 * How it is just now.  lrg_action_state_init() gives a clean, cold and new one.
 *
 * Since: 0.52
 */
struct _LrgActionState
{
	gdouble drag;
	gdouble sticks;
	gdouble bore;
	gdouble block;
	gdouble wall;
	gdouble spring;
	gdouble extractor;
	gdouble lips;
	gdouble primer;
};

/**
 * lrg_action_state_init:
 * @state: (out caller-allocates): clean, cold and new
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_state_init (LrgActionState *state);

typedef struct _LrgActionReading LrgActionReading;

/**
 * LrgActionReading:
 * @slide: m that slide, bolt or pump is back
 * @speed: m/s, over 0 backwards
 * @barrel: m that the barrel is back with it
 * @unlocked: 0 to 1, how far the barrel is tilted or the bolt is turned
 * @hammer: 0 at the primer, 1 cocked
 * @trigger: 0 to 1
 * @drum: turns of a drum since it was made; one chamber is 1 / capacity
 * @loaded: whether a cartridge is in the chamber
 * @spent: whether an empty case is
 * @held_open: whether it is held open
 * @magazine: whether there is a magazine in it
 * @left: cartridges in that
 * @case_back: m that the case or cartridge which is pulled out is behind its place
 * @round_up: 0 in the magazine to 1 in the chamber, of the cartridge that is fed
 * @jam: what is wrong
 * @hand: what hands do
 * @hand_part: 0 to 1, how much of that is done
 * @belt: how far the next cartridge of a belt is from where it is taken out: 1 for all of the
 *   way from one to the next, 0 for there; 0 without a belt (Since: 0.55)
 * @link: whether an empty link lies in the feed tray (Since: 0.55)
 *
 * Where all its parts are: what a model of it is moved by.
 *
 * Since: 0.52
 */
struct _LrgActionReading
{
	gdouble       slide;
	gdouble       speed;
	gdouble       barrel;
	gdouble       unlocked;
	gdouble       hammer;
	gdouble       trigger;
	gdouble       drum;
	gboolean      loaded;
	gboolean      spent;
	gboolean      held_open;
	gboolean      magazine;
	guint         left;
	gdouble       case_back;
	gdouble       round_up;
	LrgActionJam  jam;
	LrgActionHand hand;
	gdouble       hand_part;
	gdouble       belt;
	gboolean      link;
};

typedef struct _LrgActionThrown LrgActionThrown;

/**
 * LrgActionThrown:
 * @live: whether it was a cartridge and not an empty case
 * @speed: m/s that it leaves the port with
 * @spin: radians a second end over end
 * @hot: K of the case
 *
 * What the ejector threw out last.
 *
 * Since: 0.52
 */
struct _LrgActionThrown
{
	gboolean live;
	gdouble  speed;
	gdouble  spin;
	gdouble  hot;
};

#define LRG_TYPE_ACTION (lrg_action_get_type ())

/**
 * LrgAction:
 *
 * The moving parts of one gun, as masses, springs and friction.  Nothing in it is a chance:
 * a weak cartridge, dirt or a tired spring give the slide too little, and where it stops
 * decides what is jammed.  It is an #LrgSimStateful.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAction, lrg_action, LRG, ACTION, GObject)

/**
 * lrg_action_new:
 * @spec: its parts
 * @cartridge: what it is made for
 * @error: return location for an error
 *
 * Closed, not cocked, with a full magazine and nothing in the chamber; a revolver has its
 * drum full.
 *
 * Returns: (transfer full) (nullable): the action, or %NULL when there can be no such one
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgAction * lrg_action_new (const LrgActionSpec  *spec,
                            LrgCartridge         *cartridge,
                            GError              **error);

/**
 * lrg_action_get_spec:
 * @self: an #LrgAction
 * @out: (out caller-allocates): its parts
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_get_spec (LrgAction     *self,
                          LrgActionSpec *out);

/**
 * lrg_action_get_cartridge:
 * @self: an #LrgAction
 *
 * Returns: (transfer none): what it fires
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_action_get_cartridge (LrgAction *self);

/**
 * lrg_action_set_state:
 * @self: an #LrgAction
 * @state: (nullable): how it is just now, %NULL for clean, cold and new
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_set_state (LrgAction            *self,
                           const LrgActionState *state);

/**
 * lrg_action_set_seed:
 * @self: an #LrgAction
 * @seed: the same one gives the same cartridges
 *
 * No two cartridges have quite the same charge (@varies of #LrgCartridgeSpec).  This is
 * for those that are put in from now on.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_set_seed (LrgAction *self,
                          guint64    seed);

/**
 * lrg_action_load:
 * @self: an #LrgAction
 * @strengths: (array length=n) (nullable): of each cartridge from the first on, 1 for one as
 *   it should be, 0 for a dud; %NULL for good ones, no two of which are quite the same
 * @n: how many; no more than fit go in
 *
 * Fills the magazine, or the drum, and puts it in.  What is in the chamber stays.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_load (LrgAction     *self,
                      const gdouble *strengths,
                      guint          n);

/**
 * lrg_action_set_trigger:
 * @self: an #LrgAction
 * @pulled: whether a finger pulls it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_set_trigger (LrgAction *self,
                             gboolean   pulled);

/**
 * lrg_action_cook_off:
 * @self: an #LrgAction
 *
 * The chamber is so hot that the cartridge in it goes off, whether somebody pulls the
 * trigger or not.  Nothing when there is none, or when it is open.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_cook_off (LrgAction *self);

/**
 * lrg_action_do:
 * @self: an #LrgAction
 * @what: what hands do next; it is done over the following steps
 *
 * Returns: %FALSE while hands are still busy
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_action_do (LrgAction     *self,
                        LrgActionHand  what);

/**
 * lrg_action_get_remedy:
 * @self: an #LrgAction
 *
 * What somebody who knows their gun does next about what is wrong: a tap and a rack for a
 * cartridge that did not fire, the magazine out first for two in one place, a rod for a
 * bullet that is stuck.  Ask again when that is done.
 *
 * Returns: what to do; %LRG_ACTION_HAND_NONE when it is ready to fire
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgActionHand lrg_action_get_remedy (LrgAction *self);

/**
 * lrg_action_step:
 * @self: an #LrgAction
 * @seconds: how long
 *
 * Returns: what happened
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgActionEvent lrg_action_step (LrgAction *self,
                                gdouble    seconds);

/**
 * lrg_action_read:
 * @self: an #LrgAction
 * @out: (out caller-allocates): where its parts are
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_action_read (LrgAction        *self,
                      LrgActionReading *out);

/**
 * lrg_action_get_shot:
 * @self: an #LrgAction
 * @out: (out caller-allocates): the last shot, inside the barrel
 *
 * Returns: %FALSE when there was none
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_action_get_shot (LrgAction       *self,
                              LrgInteriorShot *out);

/**
 * lrg_action_get_thrown:
 * @self: an #LrgAction
 * @out: (out caller-allocates): what was thrown out last
 *
 * Returns: %FALSE when nothing was
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_action_get_thrown (LrgAction       *self,
                                LrgActionThrown *out);

G_END_DECLS
