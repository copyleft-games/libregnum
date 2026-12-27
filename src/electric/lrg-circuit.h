/* lrg-circuit.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCircuit: sources, wires, switches and what they feed, solved exactly.
 * Nodes are points of metal at one voltage; parts join them.  Alternating
 * current is reckoned in RMS values with a power factor, without phase.
 *
 * docs/modules/electric/circuit.org has the equations, their sources and limits.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_CIRCUIT (lrg_circuit_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCircuit, lrg_circuit, LRG, CIRCUIT, GObject)

/**
 * LRG_CIRCUIT_EARTH:
 *
 * The node that is the ground everybody stands on: 0 V, always there.
 *
 * Since: 0.42
 */
#define LRG_CIRCUIT_EARTH (0)

/**
 * LRG_CIRCUIT_MAX_NODES:
 *
 * How many nodes, and how many parts, one circuit can have.
 *
 * Since: 0.42
 */
#define LRG_CIRCUIT_MAX_NODES (65535)

/**
 * LRG_CIRCUIT_LEAST_OHMS:
 *
 * No part has less resistance than this; one that asks for less gets it.
 *
 * Since: 0.42
 */
#define LRG_CIRCUIT_LEAST_OHMS (1e-5)

/**
 * LRG_CIRCUIT_MOST_OHMS:
 *
 * What resists more than this lets nothing through at all.
 *
 * Since: 0.42
 */
#define LRG_CIRCUIT_MOST_OHMS (1e8)

#define LRG_CIRCUIT_ERROR (lrg_circuit_error_quark ())

/**
 * LrgCircuitError:
 * @LRG_CIRCUIT_ERROR_NODE: a part names a node that is not there, or one twice
 * @LRG_CIRCUIT_ERROR_VALUE: a number is not one, or cannot be
 * @LRG_CIRCUIT_ERROR_FULL: there is no room for another one
 * @LRG_CIRCUIT_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong. Nothing has changed when one is reported.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_CIRCUIT_ERROR_NODE,
	LRG_CIRCUIT_ERROR_VALUE,
	LRG_CIRCUIT_ERROR_FULL,
	LRG_CIRCUIT_ERROR_STATE
} LrgCircuitError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_circuit_error_quark (void);

/**
 * LrgCircuitKind:
 * @LRG_CIRCUIT_KIND_RESISTOR: a wire, a heater, a coil: `ohms`
 * @LRG_CIRCUIT_KIND_SOURCE: `volts` behind `ohms`; `hertz` 0 is direct current
 * @LRG_CIRCUIT_KIND_BATTERY: a source of about `volts` that holds `watt_hours`:
 *   of 12 V it has 11.8 when empty and 12.7 when full; it takes charge from a
 *   higher voltage
 * @LRG_CIRCUIT_KIND_SWITCH: `ohms` when closed
 * @LRG_CIRCUIT_KIND_FUSE: melts by its `curve` for `amps`; to be renewed
 * @LRG_CIRCUIT_KIND_BREAKER: opens by its `curve` for `amps`; to be closed again
 * @LRG_CIRCUIT_KIND_RESIDUAL: two poles, @a to @b and @c to @d, that open when
 *   what goes out by one does not come back by the other: `amps` is the
 *   difference it is made for, 0.03 for people
 * @LRG_CIRCUIT_KIND_TRANSFORMER: @a and @b are one winding, @c and @d the other,
 *   which has `ratio` times its voltage; only for alternating current
 * @LRG_CIRCUIT_KIND_LAMP: a filament of `watts` at `volts`: cold it resists a
 *   fifteenth
 * @LRG_CIRCUIT_KIND_LOAD: draws `watts` whatever the voltage, as electronics do;
 *   under half of `volts` it draws less
 * @LRG_CIRCUIT_KIND_ONE_WAY: lets current through only from @a to @b, and takes
 *   `volts` for it: a diode, a charger
 *
 * What a part is.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_CIRCUIT_KIND_RESISTOR,
	LRG_CIRCUIT_KIND_SOURCE,
	LRG_CIRCUIT_KIND_BATTERY,
	LRG_CIRCUIT_KIND_SWITCH,
	LRG_CIRCUIT_KIND_FUSE,
	LRG_CIRCUIT_KIND_BREAKER,
	LRG_CIRCUIT_KIND_RESIDUAL,
	LRG_CIRCUIT_KIND_TRANSFORMER,
	LRG_CIRCUIT_KIND_LAMP,
	LRG_CIRCUIT_KIND_LOAD,
	LRG_CIRCUIT_KIND_ONE_WAY
} LrgCircuitKind;

/**
 * LrgCircuitCurve:
 * @LRG_CIRCUIT_CURVE_GG: a fuse for wires, slow for a start, quick for a short
 *   (IEC 60269-1)
 * @LRG_CIRCUIT_CURVE_B: a breaker that opens at once at 3 to 5 times its amperes
 *   (IEC 60898-1)
 * @LRG_CIRCUIT_CURVE_C: at 5 to 10 times: for motors
 * @LRG_CIRCUIT_CURVE_D: at 10 to 20 times: for transformers and welding
 *
 * How long a fuse or a breaker bears how much.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_CIRCUIT_CURVE_GG,
	LRG_CIRCUIT_CURVE_B,
	LRG_CIRCUIT_CURVE_C,
	LRG_CIRCUIT_CURVE_D
} LrgCircuitCurve;

#define LRG_TYPE_CIRCUIT_CURVE (lrg_circuit_curve_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_circuit_curve_get_type (void) G_GNUC_CONST;

typedef struct _LrgCircuitPart    LrgCircuitPart;
typedef struct _LrgCircuitReading LrgCircuitReading;
typedef struct _LrgCircuitLedger  LrgCircuitLedger;

/**
 * LrgCircuitPart:
 * @kind: what it is
 * @a: a node, or %LRG_CIRCUIT_EARTH; of a source its plus
 * @b: the other node
 * @c: of a residual-current device and a transformer the second pair
 * @d: likewise
 * @ohms: its resistance; of a source and a battery the one inside; of a
 *   transformer that of its windings as seen from @c and @d
 * @volts: see #LrgCircuitKind
 * @amps: what a fuse, a breaker or a residual-current device is made for
 * @watts: of a lamp and a load; of a transformer what it takes with nothing
 *   behind it, at @volts between @a and @b
 * @power_factor: of a load: watts by volts times amperes; 0 counts as 1
 * @hertz: of a source; 0 for direct current
 * @ratio: of a transformer
 * @watt_hours: of a battery
 * @level: 0 empty .. 1 full: of a battery when it is added
 * @curve: of a fuse and a breaker
 * @open: whether it starts open
 *
 * A part. What is not for its kind is not looked at. Fill it with zeros first.
 *
 * Since: 0.42
 */
struct _LrgCircuitPart
{
	LrgCircuitKind  kind;
	guint           a;
	guint           b;
	guint           c;
	guint           d;
	gdouble         ohms;
	gdouble         volts;
	gdouble         amps;
	gdouble         watts;
	gdouble         power_factor;
	gdouble         hertz;
	gdouble         ratio;
	gdouble         watt_hours;
	gdouble         level;
	LrgCircuitCurve curve;
	gboolean        open;
};

/**
 * LrgCircuitReading:
 * @volts: from `a` to `b`
 * @amps: that go through it from `a` to `b`; a source that feeds something has
 *   less than nothing here
 * @second_amps: of a residual-current device and a transformer from `c` to `d`
 * @watts: heat and work it takes; less than nothing for what gives
 * @volt_amps: what the wires to it have to carry, never less than nothing
 * @closed: whether current could go through
 * @broken: a melted fuse or a burnt lamp, to be renewed
 * @level: of a battery, 0 empty .. 1 full
 * @kelvin: of the filament of a lamp
 * @worn: 0 new .. 1 opens or burns out now
 *
 * What a part is doing.
 *
 * Since: 0.42
 */
struct _LrgCircuitReading
{
	gdouble  volts;
	gdouble  amps;
	gdouble  second_amps;
	gdouble  watts;
	gdouble  volt_amps;
	gboolean closed;
	gboolean broken;
	gdouble  level;
	gdouble  kelvin;
	gdouble  worn;
};

/**
 * LrgCircuitLedger:
 * @given: J that sources and batteries gave
 * @stored: J that went into batteries
 * @heat: J that became heat in wires, windings, fuses, inside sources
 * @used: J that lamps and loads took
 *
 * Where the energy went since the circuit was made: @given is the sum of the
 * others.
 *
 * Since: 0.42
 */
struct _LrgCircuitLedger
{
	gdouble given;
	gdouble stored;
	gdouble heat;
	gdouble used;
};

/**
 * lrg_circuit_new:
 *
 * Returns: (transfer full): a circuit with nothing but the earth
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgCircuit * lrg_circuit_new (void);

/* ==========================================================================
 * Building it
 * ========================================================================== */

/**
 * lrg_circuit_add_node:
 * @self: an #LrgCircuit
 *
 * Returns: the number of a new node, 0 when there are %LRG_CIRCUIT_MAX_NODES
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_circuit_add_node (LrgCircuit *self);

/**
 * lrg_circuit_remove_node:
 * @self: an #LrgCircuit
 * @node: a node
 *
 * Takes a node away, and all parts at it.
 *
 * Returns: %FALSE for the earth and for one that is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_remove_node (LrgCircuit *self,
                                  guint       node);

/**
 * lrg_circuit_has_node:
 * @self: an #LrgCircuit
 * @node: a number
 *
 * Returns: whether there is such a node
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_has_node (LrgCircuit *self,
                               guint       node);

/**
 * lrg_circuit_add:
 * @self: an #LrgCircuit
 * @part: what to add
 * @error: (nullable): return location for an #LrgCircuitError
 *
 * Returns: the number of the new part, 0 on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_circuit_add (LrgCircuit            *self,
                       const LrgCircuitPart  *part,
                       GError               **error);

/**
 * lrg_circuit_add_resistor:
 * @self: an #LrgCircuit
 * @a: a node
 * @b: another
 * @ohms: between them
 *
 * The commonest part in short.
 *
 * Returns: its number, 0 when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_circuit_add_resistor (LrgCircuit *self,
                                guint       a,
                                guint       b,
                                gdouble     ohms);

/**
 * lrg_circuit_add_source:
 * @self: an #LrgCircuit
 * @plus: a node
 * @minus: another
 * @volts: between them with nothing connected
 * @ohms: inside it: the volts it loses for each ampere
 * @hertz: 0 for direct current
 *
 * Returns: its number, 0 when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_circuit_add_source (LrgCircuit *self,
                              guint       plus,
                              guint       minus,
                              gdouble     volts,
                              gdouble     ohms,
                              gdouble     hertz);

/**
 * lrg_circuit_remove:
 * @self: an #LrgCircuit
 * @part: the number of a part
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_remove (LrgCircuit *self,
                             guint       part);

/**
 * lrg_circuit_get:
 * @self: an #LrgCircuit
 * @part: the number of a part
 * @out: (out caller-allocates): what it was added as, with what was set since
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_get (LrgCircuit     *self,
                          guint           part,
                          LrgCircuitPart *out);

/**
 * lrg_circuit_list_parts:
 * @self: an #LrgCircuit
 * @n_parts: (out): how many there are
 *
 * Returns: (transfer full) (array length=n_parts): their numbers, in the order
 *   of their places
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint * lrg_circuit_list_parts (LrgCircuit *self,
                                guint      *n_parts);

/* ==========================================================================
 * Using it
 * ========================================================================== */

/**
 * lrg_circuit_set_closed:
 * @self: an #LrgCircuit
 * @part: a part of any kind
 * @closed: %FALSE lets nothing through
 *
 * Throws a switch or a breaker, or cuts any other part off.
 *
 * Returns: %FALSE when it is not there, or when it is to be closed and broken:
 *   see lrg_circuit_renew()
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_set_closed (LrgCircuit *self,
                                 guint       part,
                                 gboolean    closed);

/**
 * lrg_circuit_set_volts:
 * @self: an #LrgCircuit
 * @part: a source
 * @volts: its new voltage; less than nothing turns it round
 *
 * For a generator whose speed changes. This alone costs little: the matrix
 * stays as it is.
 *
 * Returns: %FALSE when it is no source or @volts is no number
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_set_volts (LrgCircuit *self,
                                guint       part,
                                gdouble     volts);

/**
 * lrg_circuit_set_ohms:
 * @self: an #LrgCircuit
 * @part: a part that has `ohms`
 * @ohms: its new resistance
 *
 * Returns: %FALSE when it is not there or @ohms cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_set_ohms (LrgCircuit *self,
                               guint       part,
                               gdouble     ohms);

/**
 * lrg_circuit_set_watts:
 * @self: an #LrgCircuit
 * @part: a load
 * @watts: what it wants from now on
 *
 * Returns: %FALSE when it is no load or @watts cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_set_watts (LrgCircuit *self,
                                guint       part,
                                gdouble     watts);

/**
 * lrg_circuit_renew:
 * @self: an #LrgCircuit
 * @part: a fuse, a lamp or a battery
 *
 * Puts a new one in: a fuse that has not melted, a lamp that is cold and has not
 * burnt, a full battery. It is closed then.
 *
 * Returns: %FALSE for other kinds
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_renew (LrgCircuit *self,
                            guint       part);

/**
 * lrg_circuit_solve:
 * @self: an #LrgCircuit
 *
 * Works out all voltages and currents as things are now, without letting time
 * pass. What reads them does this by itself when something has changed.
 *
 * Returns: %FALSE when parts that depend on their own voltage did not settle in
 *   the 8 rounds they have, as with a load that is more than its source can give
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_solve (LrgCircuit *self);

/**
 * lrg_circuit_step:
 * @self: an #LrgCircuit
 * @seconds: how long
 *
 * Lets time pass: batteries fill and empty, filaments glow, fuses melt, breakers
 * open. #LrgCircuit::opened tells of each that did, once all of it is done.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_circuit_step (LrgCircuit *self,
                       gdouble     seconds);

/* ==========================================================================
 * Reading it
 * ========================================================================== */

/**
 * lrg_circuit_get_supply:
 * @self: an #LrgCircuit
 * @part: a source
 * @volts: (out): what there would be between its ends if it were not there
 * @ohms: (out): inside all that is behind these; infinite when it is open, or when
 *   that is more than ten million times its own
 *
 * What a source sees of the rest of the circuit, as if that were one source. With
 * batteries, lamps and loads there it holds for small changes. Megohms are good to four
 * digits only when there are parts of milliohms beside them.
 *
 * Returns: %FALSE when there is no such source
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_get_supply (LrgCircuit *self,
                                 guint       part,
                                 gdouble    *volts,
                                 gdouble    *ohms);

/**
 * lrg_circuit_get_volts:
 * @self: an #LrgCircuit
 * @node: a node
 * @against: another, or %LRG_CIRCUIT_EARTH
 *
 * What a meter between the two shows. Two nodes that nothing joins have no
 * voltage between them that could drive a current: it is 0 then.
 *
 * Returns: V
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_circuit_get_volts (LrgCircuit *self,
                               guint       node,
                               guint       against);

/**
 * lrg_circuit_are_joined:
 * @self: an #LrgCircuit
 * @a: a node
 * @b: another
 *
 * Returns: whether a current could go from one to the other as things are now;
 *   not through a transformer
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_are_joined (LrgCircuit *self,
                                 guint       a,
                                 guint       b);

/**
 * lrg_circuit_get_hertz:
 * @self: an #LrgCircuit
 * @node: a node
 *
 * Returns: of the highest source that feeds it, also through transformers; 0 for
 *   direct current and for nothing
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_circuit_get_hertz (LrgCircuit *self,
                               guint       node);

/**
 * lrg_circuit_read:
 * @self: an #LrgCircuit
 * @part: the number of a part
 * @reading: (out caller-allocates): what it is doing
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_circuit_read (LrgCircuit        *self,
                           guint              part,
                           LrgCircuitReading *reading);

/**
 * lrg_circuit_get_ledger:
 * @self: an #LrgCircuit
 * @ledger: (out caller-allocates): where the energy went
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_circuit_get_ledger (LrgCircuit       *self,
                             LrgCircuitLedger *ledger);

/**
 * lrg_circuit_get_work:
 * @self: an #LrgCircuit
 * @orders: (out) (optional): how often the order of elimination was sought: when
 *   nodes or parts came or went
 * @factorisations: (out) (optional): how often a matrix was factorised: when a
 *   resistance changed
 * @solutions: (out) (optional): how often voltages were worked out from one
 *
 * What it had to do since it was made. A circuit in which nothing changes does
 * none of these.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_circuit_get_work (LrgCircuit *self,
                           guint64    *orders,
                           guint64    *factorisations,
                           guint64    *solutions);

/**
 * lrg_circuit_get_trip_time:
 * @curve: of a fuse or a breaker
 * @rated: the amperes it is made for
 * @amps: the amperes that go through it
 *
 * Returns: seconds until it opens when it is cold, or %INFINITY when it never does
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_circuit_get_trip_time (LrgCircuitCurve curve,
                                   gdouble         rated,
                                   gdouble         amps);

/**
 * lrg_circuit_get_residual_time:
 * @rated: the difference it is made for, 0.03 A for people
 * @amps: the difference there is
 *
 * Returns: seconds until a residual-current device opens, or %INFINITY
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_circuit_get_residual_time (gdouble rated,
                                       gdouble amps);

G_END_DECLS
