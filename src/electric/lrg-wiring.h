/* lrg-wiring.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWiring: an installation by names.  "The lamp hangs on the breaker for the
 * kitchen, over 12 m of 1.5 mm2."  It makes an LrgCircuit of that, with a live, a
 * neutral and an earth conductor everywhere, and warms the cables.
 *
 * docs/modules/electric/wiring.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-circuit.h"
#include "lrg-control-net.h"

G_BEGIN_DECLS

#define LRG_TYPE_WIRING (lrg_wiring_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWiring, lrg_wiring, LRG, WIRING, GObject)

#define LRG_WIRING_ERROR (lrg_wiring_error_quark ())

/**
 * LrgWiringError:
 * @LRG_WIRING_ERROR_NAME: a part has no name, or one that another has
 * @LRG_WIRING_ERROR_VALUE: a number of it cannot be
 * @LRG_WIRING_ERROR_SUBSTANCE: a cable is of something unknown, or that does not
 *   conduct
 * @LRG_WIRING_ERROR_FULL: there is no room for another one
 * @LRG_WIRING_ERROR_FILE: a file cannot be read or is no circuit
 * @LRG_WIRING_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong. Nothing has changed when one is reported.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_WIRING_ERROR_NAME,
	LRG_WIRING_ERROR_VALUE,
	LRG_WIRING_ERROR_SUBSTANCE,
	LRG_WIRING_ERROR_FULL,
	LRG_WIRING_ERROR_FILE,
	LRG_WIRING_ERROR_STATE
} LrgWiringError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_wiring_error_quark (void);

/**
 * LrgWiringKind:
 * @LRG_WIRING_KIND_JUNCTION: a box, a socket: things are joined to it
 * @LRG_WIRING_KIND_SOURCE: a grid, a generator, a solar panel
 * @LRG_WIRING_KIND_BATTERY: a battery
 * @LRG_WIRING_KIND_SWITCH: opens the live conductor
 * @LRG_WIRING_KIND_FUSE: melts
 * @LRG_WIRING_KIND_BREAKER: opens by itself, and can be closed
 * @LRG_WIRING_KIND_RESIDUAL: opens live and neutral when some of it goes astray
 * @LRG_WIRING_KIND_TRANSFORMER: another voltage behind it
 * @LRG_WIRING_KIND_RECTIFIER: lets the live conductor through one way
 * @LRG_WIRING_KIND_LAMP: a filament
 * @LRG_WIRING_KIND_LOAD: takes its watts at any voltage
 * @LRG_WIRING_KIND_HEATER: a resistance that takes its watts at its volts
 * @LRG_WIRING_KIND_CABLE: up to three conductors of some length
 * @LRG_WIRING_KIND_MOTOR: a winding that makes volts of its own by turning: a motor, or
 *   a generator when these are more than its supply has
 *
 * What a part of an installation is.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_WIRING_KIND_JUNCTION,
	LRG_WIRING_KIND_SOURCE,
	LRG_WIRING_KIND_BATTERY,
	LRG_WIRING_KIND_SWITCH,
	LRG_WIRING_KIND_FUSE,
	LRG_WIRING_KIND_BREAKER,
	LRG_WIRING_KIND_RESIDUAL,
	LRG_WIRING_KIND_TRANSFORMER,
	LRG_WIRING_KIND_RECTIFIER,
	LRG_WIRING_KIND_LAMP,
	LRG_WIRING_KIND_LOAD,
	LRG_WIRING_KIND_HEATER,
	LRG_WIRING_KIND_CABLE,
	LRG_WIRING_KIND_MOTOR
} LrgWiringKind;

#define LRG_TYPE_WIRING_KIND (lrg_wiring_kind_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_wiring_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgWiringHarm:
 * @LRG_WIRING_HARM_CUT: its conductors are parted at one place: cut through, torn or
 *   melted. Both ends are bare
 * @LRG_WIRING_HARM_SHORT: its insulation is gone at one place, and its conductors touch
 *   there; when it is cut as well they do not
 * @LRG_WIRING_HARM_BURNT: its insulation burns or has burnt
 *
 * What has happened to a cable.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_WIRING_HARM_CUT   = 1 << 0,
	LRG_WIRING_HARM_SHORT = 1 << 1,
	LRG_WIRING_HARM_BURNT = 1 << 2
} LrgWiringHarm;

#define LRG_TYPE_WIRING_HARM (lrg_wiring_harm_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_wiring_harm_get_type (void) G_GNUC_CONST;

typedef struct _LrgWiringHeat    LrgWiringHeat;
typedef struct _LrgWiringPart    LrgWiringPart;
typedef struct _LrgWiringReading LrgWiringReading;

/**
 * LrgWiringPart:
 * @kind: what it is
 * @from: (nullable): the name of what feeds it: its outlet is joined to the inlet of
 *   this one.  `name.in` is the inlet of the other
 * @to: (nullable): the name of what it leads to: its outlet is joined to the inlet of
 *   that.  `name.out` is the other's outlet
 * @volts: of a source, a battery, what a lamp, load or heater is made for, the
 *   first winding of a transformer, what a rectifier takes for itself, what
 *   the turning of a motor makes
 * @ohms: inside a source, a battery, a motor and a transformer; of the contacts of others
 * @hertz: of a source and of what a motor feeds, 0 for direct current
 * @amps: what a fuse, breaker or residual-current device is made for
 * @curve: of a fuse and a breaker
 * @watts: of a lamp, load or heater; what a transformer takes for itself
 * @power_factor: of a load
 * @ratio: of a transformer
 * @watt_hours: of a battery
 * @level: of a battery, 0 to 1
 * @length: of a cable, in metres
 * @area: of each conductor, in mm2
 * @cores: how many conductors a cable has: 1 live, 2 with neutral, 3 with earth
 * @conductor: (nullable): what these are of, an #LrgSubstance
 * @insulation: (nullable): what is around them, an #LrgSubstance; empty for none
 * @cooling: how well a cable gives off its heat: 1 on a wall, 0.55 inside an
 *   insulated one, 1.25 in free air
 * @earthed: whether there is an electrode in the ground here: its earth conductor
 *   is joined with it, and that of a source, a battery or the outlet of a
 *   transformer with the neutral too
 * @earth_ohms: of that electrode
 * @open: whether it starts switched off
 * @control: (nullable): what switches it: a name as in the inputs of a block of
 *   lrg_wiring_get_controls(). While there is such a thing it is closed when that is
 *   on. Not for a junction, a cable, and what protects
 *
 * A part of an installation. Begin with lrg_wiring_part_init(), then set what is
 * different.
 *
 * Since: 0.42
 */
struct _LrgWiringPart
{
	LrgWiringKind   kind;
	const gchar    *from;
	const gchar    *to;
	gdouble         volts;
	gdouble         ohms;
	gdouble         hertz;
	gdouble         amps;
	LrgCircuitCurve curve;
	gdouble         watts;
	gdouble         power_factor;
	gdouble         ratio;
	gdouble         watt_hours;
	gdouble         level;
	gdouble         length;
	gdouble         area;
	guint           cores;
	const gchar    *conductor;
	const gchar    *insulation;
	gdouble         cooling;
	gboolean        earthed;
	gdouble         earth_ohms;
	gboolean        open;
	const gchar    *control;
};

/**
 * LrgWiringReading:
 * @volts: between live and neutral where it is fed; of a source and a battery where
 *   it feeds
 * @amps: through it on the live conductor; from its outlet for a source
 * @watts: it takes; of a source and a battery what it gives, less than nothing for a
 *   battery that is charged; of a cable what becomes heat in it
 * @share: how much of what a lamp, load or heater is made for it gets, 0 to 1 and
 *   above
 * @hertz: of the current there
 * @astray: amperes of a residual-current device that do not come back
 * @casing: volts of its earth conductor against the ground
 * @kelvin: of a lamp's filament, of a cable's conductors
 * @worn: of a fuse, breaker, lamp: 0 new .. 1 opens now; of a cable its insulation
 * @level: of a battery
 * @closed: whether current could go through
 * @broken: whether it has to be renewed
 * @harm: what has happened to a cable
 * @where: at which share of its length from its inlet
 * @arc: watts of the arc between its conductors there
 * @fire: watts its insulation gives by burning
 *
 * What a part is doing.
 *
 * Since: 0.42
 */
struct _LrgWiringReading
{
	gdouble  volts;
	gdouble  amps;
	gdouble  watts;
	gdouble  share;
	gdouble  hertz;
	gdouble  astray;
	gdouble  casing;
	gdouble  kelvin;
	gdouble  worn;
	gdouble  level;
	gboolean closed;
	gboolean broken;
	LrgWiringHarm harm;
	gdouble  where;
	gdouble  arc;
	gdouble  fire;
};

/**
 * LrgWiringHeat:
 * @made: joules that current has made in cables
 * @sparks: joules of all sparks and arcs
 * @burnt: joules insulation has given by burning
 * @held: joules that are in the cables now, since each was new
 * @given: joules the cables gave to what is around them
 *
 * Where the heat of an installation went: @made is @held and @given. That of sparks
 * and of fire is not in these, and goes to whoever hears of it.
 *
 * Since: 0.42
 */
struct _LrgWiringHeat
{
	gdouble made;
	gdouble sparks;
	gdouble burnt;
	gdouble held;
	gdouble given;
};

/**
 * lrg_wiring_part_init:
 * @part: (out caller-allocates): to fill
 * @kind: what it is to be
 *
 * The usual one of its kind: a mains of 230 V and 50 Hz, a breaker for 16 A, a cable
 * of copper, 3 x 1.5 mm2 in PVC. docs/modules/electric/wiring.org lists all.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiring_part_init (LrgWiringPart *part,
                           LrgWiringKind  kind);

/**
 * lrg_wiring_new:
 *
 * Returns: (transfer full): an installation with nothing in it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgWiring * lrg_wiring_new (void);

/**
 * lrg_wiring_get_circuit:
 * @self: an #LrgWiring
 *
 * What it has made of its parts. Things may be added to it, such as somebody who
 * touches a wire; what this made must not be changed there.
 *
 * Returns: (transfer none): the circuit
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgCircuit * lrg_wiring_get_circuit (LrgWiring *self);

/**
 * lrg_wiring_set_control:
 * @self: an #LrgWiring
 * @id: a part
 * @control: (nullable): what switches it from now on, as #LrgWiringPart.control;
 *   %NULL or empty: nothing but lrg_wiring_set_closed()
 *
 * Has another block switch a part. It stays as it is until the next step.
 *
 * Returns: %FALSE when there is no such part, when control logic does not switch its
 *   kind, or when @control is not one name
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_control (LrgWiring   *self,
                                 guint        id,
                                 const gchar *control);

/**
 * lrg_wiring_get_controls:
 * @self: an #LrgWiring
 *
 * The control logic of the installation. It is reckoned at the beginning of each
 * lrg_wiring_step(), by what the meters showed after the last. Its names are apart from
 * those of the parts. What it can ask of a part is `name.` and one of `volts`, `amps`,
 * `watts`, `share`, `hertz`, `astray`, `casing`, `kelvin`, `worn`, `level`, `closed`,
 * `broken` and `harm`, see #LrgWiringReading.
 *
 * What it remembers is in the state for rollback, but not in lrg_wiring_save(): use
 * lrg_control_net_save() for that.
 *
 * Returns: (transfer none): its net
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgControlNet * lrg_wiring_get_controls (LrgWiring *self);

/**
 * lrg_wiring_add:
 * @self: an #LrgWiring
 * @name: of the new part; no other may have it
 * @part: what it is
 * @error: (nullable): return location for an #LrgWiringError
 *
 * What it is joined with need not be there yet: they join when it comes.
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wiring_add (LrgWiring            *self,
                      const gchar          *name,
                      const LrgWiringPart  *part,
                      GError              **error);

/**
 * lrg_wiring_remove:
 * @self: an #LrgWiring
 * @id: a part
 *
 * What was joined with it hangs loose, until something of that name comes again.
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_remove (LrgWiring *self,
                            guint      id);

/**
 * lrg_wiring_find:
 * @self: an #LrgWiring
 * @name: a name
 *
 * Returns: the number of the part that is called so, or 0
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wiring_find (LrgWiring   *self,
                       const gchar *name);

/**
 * lrg_wiring_get_name:
 * @self: an #LrgWiring
 * @id: a part
 *
 * Returns: (transfer none) (nullable): what it is called
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_wiring_get_name (LrgWiring *self,
                                   guint      id);

/**
 * lrg_wiring_get:
 * @self: an #LrgWiring
 * @id: a part
 * @out: (out caller-allocates): what it was added as, with what was set since; its
 *   texts stay the installation's
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_get (LrgWiring     *self,
                         guint          id,
                         LrgWiringPart *out);

/**
 * lrg_wiring_list:
 * @self: an #LrgWiring
 * @n_ids: (out): how many there are
 *
 * Returns: (transfer full) (array length=n_ids): the numbers of all parts
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint * lrg_wiring_list (LrgWiring *self,
                         guint     *n_ids);

/**
 * lrg_wiring_join:
 * @self: an #LrgWiring
 * @id: a part
 * @from: (nullable): what is to feed it from now on, %NULL for nothing
 * @to: (nullable): what it is to lead to
 *
 * Unplugs it and plugs it in elsewhere.
 *
 * Returns: %FALSE when it is not there, a name is no UTF-8, or a host decides
 *   (#LrgElectricNet)
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_join (LrgWiring   *self,
                          guint        id,
                          const gchar *from,
                          const gchar *to);

/**
 * lrg_wiring_get_loose:
 * @self: an #LrgWiring
 *
 * Returns: (transfer full) (array zero-terminated=1): "part: name" for each end
 *   that is to be joined with something that is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_wiring_get_loose (LrgWiring *self);

/**
 * lrg_wiring_set_closed:
 * @self: an #LrgWiring
 * @id: a switch, a fuse, a breaker, a residual-current device; or anything else,
 *   that is then off
 * @closed: whether current may go through
 *
 * Returns: %FALSE for what is not there, a junction, and what is broken
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_closed (LrgWiring *self,
                                guint      id,
                                gboolean   closed);

/**
 * lrg_wiring_set_volts:
 * @self: an #LrgWiring
 * @id: a source or a motor
 * @volts: with nothing connected
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_volts (LrgWiring *self,
                               guint      id,
                               gdouble    volts);

/**
 * lrg_wiring_set_ohms:
 * @self: an #LrgWiring
 * @id: a source or a motor
 * @ohms: inside it; 1e12 lets as good as nothing through
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_ohms (LrgWiring *self,
                              guint      id,
                              gdouble    ohms);

/**
 * lrg_wiring_get_supply:
 * @self: an #LrgWiring
 * @id: a motor or a source
 * @volts: (out): between live and neutral there if it were not connected
 * @ohms: (out): of all that is behind them, infinite when nothing is or it is switched off
 *
 * What a motor sees of the installation; see lrg_circuit_get_supply().
 *
 * Returns: %FALSE when there is no such part
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_get_supply (LrgWiring *self,
                                guint      id,
                                gdouble   *volts,
                                gdouble   *ohms);

/**
 * lrg_wiring_set_watts:
 * @self: an #LrgWiring
 * @id: a load or a heater
 * @watts: at its volts
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_watts (LrgWiring *self,
                               guint      id,
                               gdouble    watts);

/**
 * lrg_wiring_harm:
 * @self: an #LrgWiring
 * @id: a cable
 * @harm: %LRG_WIRING_HARM_CUT, %LRG_WIRING_HARM_SHORT or both
 * @where: at which share of its length from its inlet, 0 to 1
 *
 * Breaks a cable: an axe, a bullet, a nail. It has one broken place; what comes later
 * happens there too. lrg_wiring_renew() mends it.
 *
 * Returns: %FALSE when it is no cable, or @harm or @where cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_harm (LrgWiring     *self,
                          guint          id,
                          LrgWiringHarm  harm,
                          gdouble        where);

/**
 * lrg_wiring_get_end:
 * @self: an #LrgWiring
 * @id: a cable
 * @outlet: %FALSE for the piece at its inlet, %TRUE for the other
 * @conductor: 0 live, 1 neutral, 2 earth
 *
 * A bare end at its broken place: somebody who touches it is a resistor between this
 * node and %LRG_CIRCUIT_EARTH.
 *
 * Returns: the node in the circuit, 0 for none
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wiring_get_end (LrgWiring *self,
                          guint      id,
                          gboolean   outlet,
                          guint      conductor);

/**
 * lrg_wiring_get_heat:
 * @self: an #LrgWiring
 * @out: (out caller-allocates): the sums since it was made
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiring_get_heat (LrgWiring     *self,
                          LrgWiringHeat *out);

/**
 * lrg_wiring_renew:
 * @self: an #LrgWiring
 * @id: a fuse, a lamp, a battery, a cable that broke or wore
 *
 * Returns: %FALSE for anything else
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_renew (LrgWiring *self,
                           guint      id);

/**
 * lrg_wiring_set_ambient:
 * @self: an #LrgWiring
 * @id: a cable, or 0 for all, those to come too
 * @kelvin: how warm it is around it
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_set_ambient (LrgWiring *self,
                                 guint      id,
                                 gdouble    kelvin);

/**
 * lrg_wiring_read:
 * @self: an #LrgWiring
 * @id: a part
 * @reading: (out caller-allocates): what it is doing
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_read (LrgWiring        *self,
                          guint             id,
                          LrgWiringReading *reading);

/**
 * lrg_wiring_get_node:
 * @self: an #LrgWiring
 * @id: a part
 * @outlet: whether that side of it, else where it is fed
 * @conductor: 0 live, 1 neutral, 2 earth
 *
 * Returns: the node in lrg_wiring_get_circuit(), 0 when there is none
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wiring_get_node (LrgWiring *self,
                           guint      id,
                           gboolean   outlet,
                           guint      conductor);

/**
 * lrg_wiring_step:
 * @self: an #LrgWiring
 * @seconds: how much time passes
 *
 * Steps the circuit, and warms and cools the cables.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_wiring_step (LrgWiring *self,
                      gdouble    seconds);

/**
 * lrg_wiring_get_ampacity:
 * @part: a cable
 * @ambient: K around it
 * @kelvin: how hot its conductors may get: 343 in PVC
 *
 * Returns: the amperes that warm it so far and no further, %NAN for what is no cable
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wiring_get_ampacity (const LrgWiringPart *part,
                                 gdouble              ambient,
                                 gdouble              kelvin);

/**
 * lrg_wiring_load_data:
 * @self: an #LrgWiring
 * @data: the text of an `.rcircuit` file
 * @prefix: (nullable): put before each name in it, with a slash
 * @feed: (nullable): the name of what the file calls `feed`
 * @error: (nullable): return location for an #LrgWiringError
 *
 * Adds all parts of a file, or none of them.
 *
 * Returns: %FALSE on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_load_data (LrgWiring    *self,
                               const gchar  *data,
                               const gchar  *prefix,
                               const gchar  *feed,
                               GError      **error);

/**
 * lrg_wiring_load_file:
 * @self: an #LrgWiring
 * @path: (type filename): an `.rcircuit` file
 * @prefix: (nullable): put before each name in it, with a slash
 * @feed: (nullable): the name of what the file calls `feed`
 * @error: (nullable): return location for an #LrgWiringError
 *
 * Returns: %FALSE on error; nothing was added then
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_load_file (LrgWiring    *self,
                               const gchar  *path,
                               const gchar  *prefix,
                               const gchar  *feed,
                               GError      **error);

/**
 * lrg_wiring_to_data:
 * @self: an #LrgWiring
 *
 * Returns: (transfer full): all parts as the text of an `.rcircuit` file
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_wiring_to_data (LrgWiring *self);

/**
 * lrg_wiring_save:
 * @self: an #LrgWiring
 *
 * What has happened to its parts, by their names: for saved games. The parts are not
 * in it; to roll back or to replay use #LrgSimStateful.
 *
 * Returns: (transfer full): a text
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_wiring_save (LrgWiring *self);

/**
 * lrg_wiring_load:
 * @self: an #LrgWiring
 * @text: of lrg_wiring_save()
 * @unfit: (out) (optional) (nullable) (transfer full) (array zero-terminated=1):
 *   the names that are only in the text or only here, or are something else now;
 *   those parts stay as they are
 * @error: (nullable): return location for an #LrgWiringError
 *
 * Returns: %FALSE when the text is damaged; nothing has changed then
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wiring_load (LrgWiring     *self,
                          const gchar   *text,
                          gchar       ***unfit,
                          GError       **error);

G_END_DECLS
