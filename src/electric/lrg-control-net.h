/* lrg-control-net.h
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

G_BEGIN_DECLS

/**
 * LRG_CONTROL_ERROR:
 *
 * Error domain of control logic.
 *
 * Since: 0.42
 */
#define LRG_CONTROL_ERROR (lrg_control_error_quark ())

/**
 * LrgControlError:
 * @LRG_CONTROL_ERROR_NAME: no name, one that is taken, or one that cannot be asked for
 * @LRG_CONTROL_ERROR_VALUE: a number or a text that cannot be
 * @LRG_CONTROL_ERROR_FULL: there are too many
 * @LRG_CONTROL_ERROR_STATE: what was saved is damaged
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_CONTROL_ERROR_NAME,
	LRG_CONTROL_ERROR_VALUE,
	LRG_CONTROL_ERROR_FULL,
	LRG_CONTROL_ERROR_STATE
} LrgControlError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_control_error_quark (void);

/**
 * LrgControlKind:
 * @LRG_CONTROL_KIND_INPUT: what lrg_control_net_set() says: a button, a sensor
 * @LRG_CONTROL_KIND_AND: on while all inputs are
 * @LRG_CONTROL_KIND_OR: on while one is
 * @LRG_CONTROL_KIND_XOR: on while an odd number of them is
 * @LRG_CONTROL_KIND_LATCH: the first input switches on, the second off, and that wins
 * @LRG_CONTROL_KIND_TOGGLE: changes when the first comes on; the second switches off
 * @LRG_CONTROL_KIND_DELAY: follows the first, on after @seconds, off after @seconds_off
 * @LRG_CONTROL_KIND_PULSE: on for @seconds when the first comes on
 * @LRG_CONTROL_KIND_BLINK: @seconds on, @seconds_off off, while the first is on or there is none
 * @LRG_CONTROL_KIND_ABOVE: on from @value up, until it is less by more than @band
 * @LRG_CONTROL_KIND_BELOW: on from @value down, until it is more by more than @band
 * @LRG_CONTROL_KIND_COUNTER: how often the first came on; the second sets it to 0
 *
 * What a block of control logic does.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_CONTROL_KIND_INPUT,
	LRG_CONTROL_KIND_AND,
	LRG_CONTROL_KIND_OR,
	LRG_CONTROL_KIND_XOR,
	LRG_CONTROL_KIND_LATCH,
	LRG_CONTROL_KIND_TOGGLE,
	LRG_CONTROL_KIND_DELAY,
	LRG_CONTROL_KIND_PULSE,
	LRG_CONTROL_KIND_BLINK,
	LRG_CONTROL_KIND_ABOVE,
	LRG_CONTROL_KIND_BELOW,
	LRG_CONTROL_KIND_COUNTER
} LrgControlKind;

#define LRG_TYPE_CONTROL_KIND (lrg_control_kind_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_control_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgControlPart:
 * @kind: what it does
 * @inputs: (nullable): names of other blocks or of meters, with commas between them;
 *   a `!` before one turns it over
 * @value: of an input what it is, at first and as it was set last; what a comparator
 *   compares with, unless it has a second input for that
 * @band: how far back it has to go before a comparator changes again
 * @seconds: how long, see #LrgControlKind
 * @seconds_off: the same for off
 * @needs: (nullable): a name as in @inputs that has to have @least; without it the
 *   block is off and forgets
 * @least: see there
 *
 * A block of control logic. Begin with lrg_control_part_init().
 *
 * Since: 0.42
 */
typedef struct
{
	LrgControlKind  kind;
	const gchar    *inputs;
	gdouble         value;
	gdouble         band;
	gdouble         seconds;
	gdouble         seconds_off;
	const gchar    *needs;
	gdouble         least;
} LrgControlPart;

/**
 * lrg_control_part_init:
 * @part: (out caller-allocates): to fill
 * @kind: what it is to be
 *
 * One of its kind: 1 s for what has a time, @least 0.5, all else 0.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_control_part_init (LrgControlPart *part,
                            LrgControlKind  kind);

#define LRG_TYPE_CONTROL_NET (lrg_control_net_get_type ())

/**
 * LrgControlNet:
 *
 * Relays, timers, latches, gates and comparators that are joined by names. Each has one
 * number; from 0.5 on it is on. In a step each block is reckoned once, after those it
 * asks. Where they ask each other in a ring, the one of them that was added first is
 * seen by the others as it was in the step before.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgControlNet, lrg_control_net, LRG, CONTROL_NET, GObject)

/**
 * LrgControlMeterFunc:
 * @name: what is asked for
 * @value: (out): its number
 * @user_data: what was given with the function
 *
 * Reads what is no block of the net.
 *
 * Returns: whether there is such a thing
 *
 * Since: 0.42
 */
typedef gboolean (*LrgControlMeterFunc) (const gchar *name,
                                         gdouble     *value,
                                         gpointer     user_data);

/**
 * lrg_control_net_new:
 *
 * Returns: (transfer full): an empty one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgControlNet * lrg_control_net_new (void);

/**
 * lrg_control_net_set_meter_func:
 * @self: an #LrgControlNet
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): whom to ask
 *   for names that are no blocks
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * The net of an #LrgWiring has one already.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_control_net_set_meter_func (LrgControlNet       *self,
                                     LrgControlMeterFunc  func,
                                     gpointer             user_data,
                                     GDestroyNotify       destroy);

/**
 * lrg_control_net_add:
 * @self: an #LrgControlNet
 * @name: what it is called; without a comma, and not beginning with `!` or a space
 * @part: what it is; its texts are copied
 * @error: (nullable): return location for an #LrgControlError
 *
 * What it asks for need not be there yet.
 *
 * Returns: whether it was added
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_add (LrgControlNet         *self,
                              const gchar           *name,
                              const LrgControlPart  *part,
                              GError               **error);

/**
 * lrg_control_net_change:
 * @self: an #LrgControlNet
 * @name: a block that is there
 * @part: what it is from now on; texts are copied
 * @error: (nullable): return location for a #GError
 *
 * Describes a block anew. It keeps its place in the order, and while its kind stays
 * the same also what it remembers.
 *
 * Returns: %FALSE with an #LrgControlError when it cannot be so; it stays as it was
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_change (LrgControlNet         *self,
                                 const gchar           *name,
                                 const LrgControlPart  *part,
                                 GError               **error);

/**
 * lrg_control_net_remove:
 * @self: an #LrgControlNet
 * @name: which
 *
 * Returns: whether it was there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_remove (LrgControlNet *self,
                                 const gchar   *name);

/**
 * lrg_control_net_get_part:
 * @self: an #LrgControlNet
 * @name: which
 * @part: (out caller-allocates): what it is; its texts are those of the net
 *
 * Returns: whether it is there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_get_part (LrgControlNet  *self,
                                   const gchar    *name,
                                   LrgControlPart *part);

/**
 * lrg_control_net_list:
 * @self: an #LrgControlNet
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all blocks in the
 *   order in which they were added
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_control_net_list (LrgControlNet *self);

/**
 * lrg_control_net_get_loose:
 * @self: an #LrgControlNet
 *
 * What is asked for and not there. It counts as 0, so with a `!` it is on.
 *
 * Returns: (transfer full) (array zero-terminated=1): `block: name` of each
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_control_net_get_loose (LrgControlNet *self);

/**
 * lrg_control_net_set:
 * @self: an #LrgControlNet
 * @name: a block of %LRG_CONTROL_KIND_INPUT
 * @value: its number from now on
 *
 * Returns: whether there is such an input, and @value is a number
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_set (LrgControlNet *self,
                              const gchar   *name,
                              gdouble        value);

/**
 * lrg_control_net_get:
 * @self: an #LrgControlNet
 * @name: a name as in the inputs of a block: also a meter, and with `!`
 * @value: (out) (optional): its number since the last step
 *
 * Returns: whether there is such a thing
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_get (LrgControlNet *self,
                              const gchar   *name,
                              gdouble       *value);

/**
 * lrg_control_net_is_on:
 * @self: an #LrgControlNet
 * @name: as for lrg_control_net_get()
 *
 * Returns: whether it is there and has 0.5 or more
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_is_on (LrgControlNet *self,
                                const gchar   *name);

/**
 * lrg_control_net_step:
 * @self: an #LrgControlNet
 * @seconds: how much time passes
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_control_net_step (LrgControlNet *self,
                           gdouble        seconds);

/**
 * lrg_control_net_save:
 * @self: an #LrgControlNet
 *
 * What each block remembers, by its name, for a saved game. The blocks themselves are
 * those of the level.
 *
 * Returns: (transfer full): a text
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_control_net_save (LrgControlNet *self);

/**
 * lrg_control_net_load:
 * @self: an #LrgControlNet
 * @text: from lrg_control_net_save()
 * @error: (nullable): return location for an #LrgControlError
 *
 * Blocks that are not in both, or are of another kind now, stay as they are.
 *
 * Returns: whether it could be read; if not, nothing has changed
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_net_load (LrgControlNet  *self,
                               const gchar    *text,
                               GError        **error);

G_END_DECLS
