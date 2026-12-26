/* lrg-strike.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One blow between two things, worked out once for both.  The force that comes up
 * between them is no larger than what the weaker of them bears; whatever gives way
 * takes its share of the energy, and the shares add up.  No table says who wins: an ice
 * hammer breaks on a steel nail and an iron one drives it by their numbers alone.
 *
 * It belongs to the part "striking" of #LrgSubstanceParts, which is off.  What is here
 * needs no level and no switch: whoever calls it wants it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-failure.h"
#include "lrg-substance.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LrgStrikerForm:
 * @LRG_STRIKER_LUMP: as thick as it is wide, more or less: a hammer, a brick, a ball
 * @LRG_STRIKER_PLATE: thin along the blow: a pane, a board, the wall of a bottle
 * @LRG_STRIKER_ROD: long along the blow and thin across it: a nail, a stake
 *
 * What shape a thing has for a blow.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_STRIKER_LUMP,
	LRG_STRIKER_PLATE,
	LRG_STRIKER_ROD
} LrgStrikerForm;

LRG_AVAILABLE_IN_ALL
GType lrg_striker_form_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STRIKER_FORM (lrg_striker_form_get_type ())

typedef struct _LrgStriker LrgStriker;

/**
 * LrgStriker:
 * @form: its shape
 * @nose: how it is where it touches: a flat face, a round one, or an edge or a corner
 *   (pointed)
 * @ask: (scope forever): who knows its numbers
 * @substance: (nullable): given to @ask
 * @temperature: K
 * @wetness: kg of water by kg of dry material
 * @radius: m: of a flat face, or of the curve of a round one
 * @width: m across the blow, the short way: of a rod its shank, of a plate from edge to
 *   edge
 * @height: m across the blow, the long way
 * @thickness: m along the blow: the length of a rod
 * @mass: kg behind the point it touches with; 0: it does not move
 * @held: the edges of a plate cannot turn
 * @backed: it lies on something solid: it cannot bend
 * @free_length: m of a rod that nothing holds from the side
 * @lean: radians between the blow and the length of a rod
 * @offset: m the blow is beside the middle of a rod
 * @bent: radians a rod is bent already
 * @grip: friction between the two; 0: not known, 0.3 is taken
 * @loose: kg that have to be set going before anything else moves: a nail in its board.
 *   Of a plate that can bend it is a quarter of it at least
 * @gives: N at which it goes into what it stands in; 0: it stands in nothing
 * @gives_rise: N/m by which more it takes the deeper it goes
 * @gives_knee: m after which it is @gives_rise_after; 0: never
 * @gives_rise_after: N/m
 * @gives_room: m it can go
 * @seat: N at which its head goes into what it lies on by then; 0: it has none
 * @seat_room: m the head can go in
 *
 * One of the two things that strike each other.
 *
 * Since: 0.38
 */
struct _LrgStriker
{
	LrgStrikerForm      form;
	LrgLoadNose         nose;
	LrgSubstanceAskFunc ask;
	gpointer            substance;
	gdouble             temperature;
	gdouble             wetness;
	gdouble             radius;
	gdouble             width;
	gdouble             height;
	gdouble             thickness;
	gdouble             mass;
	gboolean            held;
	gboolean            backed;
	gdouble             free_length;
	gdouble             lean;
	gdouble             offset;
	gdouble             bent;
	gdouble             grip;
	gdouble             loose;
	gdouble             gives;
	gdouble             gives_rise;
	gdouble             gives_knee;
	gdouble             gives_rise_after;
	gdouble             gives_room;
	gdouble             seat;
	gdouble             seat_room;
};

LRG_AVAILABLE_IN_ALL
GType lrg_striker_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STRIKER (lrg_striker_get_type ())

/**
 * lrg_striker_copy:
 * @self: an #LrgStriker
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStriker * lrg_striker_copy (const LrgStriker *self);

/**
 * lrg_striker_free:
 * @self: (nullable): an #LrgStriker
 *
 * Frees a copy.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_striker_free (LrgStriker *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgStriker, lrg_striker_free)

/**
 * lrg_striker_init:
 * @self: (out caller-allocates): an #LrgStriker
 * @form: its shape
 * @ask: (scope forever) (nullable): who knows its numbers, such as lrg_substance_ask();
 *   %NULL: it is said later, with lrg_striker_set_substance()
 * @substance: (nullable): given to @ask
 * @width: m across the blow
 * @thickness: m along it
 * @mass: kg behind the point; 0: it does not move
 *
 * A thing with a flat face as wide as it is, square across, at 293.15 K and dry.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_striker_init (LrgStriker          *self,
                       LrgStrikerForm       form,
                       LrgSubstanceAskFunc  ask,
                       gpointer             substance,
                       gdouble              width,
                       gdouble              thickness,
                       gdouble              mass);

/**
 * lrg_striker_set_substance:
 * @self: an #LrgStriker
 * @substance: (nullable): what it is made of; it has to outlive @self
 *
 * For scripts, which cannot give a function.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_striker_set_substance (LrgStriker   *self,
                                LrgSubstance *substance);

/**
 * LRG_STRIKE_NAME_SIZE:
 *
 * Bytes of the name of a way to give, with the zero.
 *
 * Since: 0.38
 */
#define LRG_STRIKE_NAME_SIZE (24)

typedef struct _LrgStrikeWay LrgStrikeWay;

/**
 * LrgStrikeWay:
 * @name: (array fixed-size=24) (element-type gchar): which registered way it is
 * @way: what kind of thing that is
 * @side: whose it is: 0 the first, 1 the second
 * @force: N at which it begins to give
 * @rise: N/m by which more it takes the further it goes; 0: always as much
 * @knee: m after which it is @rise_after; 0: never
 * @rise_after: N/m
 * @most: N it never takes more than; 0: no such limit
 * @travel: m it can give; 0: as far as it goes
 * @energy: J that go when it begins, as into new faces of a crack
 * @after: N it still bears once it has begun, when that is less than @force: what
 *   buckles; 0: as much as before
 * @whole: all of the thing has to move for it, as when a plate bends or a nail goes in:
 *   what is loose of it is set going before.  Otherwise it is where the two touch
 * @event: it does not give, it happens: a crack; when the force gets to @force
 * @ends: when it has given as far as it can, or when it happened, it bears nothing any
 *   more.  Otherwise it is as far as it goes, and the force may rise again
 * @happened: whether it came to that; filled in
 * @gone: m it gave; filled in
 * @took: J it took; filled in
 *
 * One way for one of the two to give.
 *
 * Since: 0.38
 */
struct _LrgStrikeWay
{
	gchar         name[LRG_STRIKE_NAME_SIZE];
	LrgFailureWay way;
	guint         side;
	gdouble       force;
	gdouble       rise;
	gdouble       knee;
	gdouble       rise_after;
	gdouble       most;
	gdouble       travel;
	gdouble       energy;
	gdouble       after;
	gboolean      whole;
	gboolean      event;
	gboolean      ends;
	gboolean      happened;
	gdouble       gone;
	gdouble       took;
};

LRG_AVAILABLE_IN_ALL
GType lrg_strike_way_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STRIKE_WAY (lrg_strike_way_get_type ())

typedef struct _LrgStrikeCase LrgStrikeCase;

/**
 * LrgStrikeCase:
 * @own: the one that is asked about
 * @other: the one it meets
 * @radius: m of the largest face the two can touch with
 * @curve: m, the radius of a ball that would touch a plane as these two touch; 0: they
 *   are flat
 * @speed: m/s they come together with
 * @energy: J there are
 * @thing: (nullable): whose settings count
 * @pressure: Pa at which the one that is asked about gives where they touch
 *
 * What a way to give is asked about.
 *
 * Since: 0.38
 */
struct _LrgStrikeCase
{
	const LrgStriker *own;
	const LrgStriker *other;
	gdouble           radius;
	gdouble           curve;
	gdouble           speed;
	gdouble           energy;
	GObject          *thing;
	gdouble           pressure;
};

LRG_AVAILABLE_IN_ALL
GType lrg_strike_case_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STRIKE_CASE (lrg_strike_case_get_type ())

/**
 * lrg_strike_case_ask:
 * @self: an #LrgStrikeCase
 * @property: a name
 * @rate: of loading, 1/s, 0 for slowly
 * @otherwise: when nobody knows it
 *
 * A number of what the one asked about is made of, in the state it is in.
 *
 * Returns: the number
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_case_ask (const LrgStrikeCase *self,
                             const gchar         *property,
                             gdouble              rate,
                             gdouble              otherwise);

/**
 * lrg_strike_case_get_pressure:
 * @self: an #LrgStrikeCase
 *
 * Returns: Pa on the face between the two at which the one asked about gives way:
 *   between its strength when it is pressed and its hardness, by how much of it there
 *   is round the face; %G_MAXDOUBLE for rubber and its like
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_case_get_pressure (const LrgStrikeCase *self);

/**
 * LrgStrikeFunc:
 * @about: what is asked about
 * @way: empty; to be filled
 * @user_data: the data given with it
 *
 * A way for one of two things to give when they strike each other: at which force, and
 * what it takes to go on.  It is asked once for each of the two, has to say the same
 * for the same case, and may be called from any thread.
 *
 * Returns: %FALSE when it does not apply
 *
 * Since: 0.38
 */
typedef gboolean (*LrgStrikeFunc) (const LrgStrikeCase *about,
                                   LrgStrikeWay        *way,
                                   gpointer             user_data);

/**
 * lrg_strike_register:
 * @name: a short name; that of one that is there replaces it
 * @func: (scope notified) (closure user_data) (destroy destroy): the way to give
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Adds a way for two to give.  The built-in ones came in by this door too: "dent",
 * "crumble", "crack", "split", "squash", "buckle", "bend", "break", "goes in", "seat".
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strike_register (const gchar    *name,
                          LrgStrikeFunc   func,
                          gpointer        user_data,
                          GDestroyNotify  destroy);

/**
 * lrg_strike_unregister:
 * @name: the name of a way
 *
 * Returns: whether it was there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strike_unregister (const gchar *name);

/**
 * lrg_strike_restore:
 *
 * The built-in ways and no others.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strike_restore (void);

/**
 * lrg_strike_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names, in the order they are
 *   asked
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_strike_list (void);

/**
 * LrgStrike:
 *
 * What came of a blow between two.
 *
 * Since: 0.38
 */
typedef struct _LrgStrike LrgStrike;

LRG_AVAILABLE_IN_ALL
GType lrg_strike_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_STRIKE (lrg_strike_get_type ())

/**
 * lrg_strike_new:
 * @first: one of the two
 * @second: the other
 * @speed: m/s they come together with, along the line between them
 * @thing: (nullable): a thing or a level whose settings of "striking" count; %NULL:
 *   those of the game
 *
 * Works out a blow.  It is the same to the bit when the two change places.
 *
 * Returns: (transfer full): what comes of it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStrike * lrg_strike_new (const LrgStriker *first,
                            const LrgStriker *second,
                            gdouble           speed,
                            GObject          *thing);

/**
 * lrg_strike_copy:
 * @self: an #LrgStrike
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStrike * lrg_strike_copy (const LrgStrike *self);

/**
 * lrg_strike_free:
 * @self: (nullable): an #LrgStrike
 *
 * Frees it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strike_free (LrgStrike *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgStrike, lrg_strike_free)

/**
 * lrg_strike_get_force:
 * @self: an #LrgStrike
 *
 * Returns: N, the most there was between the two
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_get_force (const LrgStrike *self);

/**
 * lrg_strike_get_energy:
 * @self: an #LrgStrike
 * @out_motion: (out) (optional): J of motion the two have against each other afterwards
 * @out_first: (out) (optional): J that went into the first: dents, cracks, bending, and
 *   the hole it was driven into
 * @out_second: (out) (optional): J that went into the second
 * @out_pieces: (out) (optional): J of motion in what flies off
 * @out_heat: (out) (optional): J that are sound and warmth
 *
 * Where the energy went.  The five add up to what came.
 *
 * Returns: J that came: half the mass that counts times the square of the speed, times
 *   the factor of "striking"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_get_energy (const LrgStrike *self,
                               gdouble         *out_motion,
                               gdouble         *out_first,
                               gdouble         *out_second,
                               gdouble         *out_pieces,
                               gdouble         *out_heat);

/**
 * lrg_strike_get_speed_after:
 * @self: an #LrgStrike
 *
 * Returns: m/s the two still come together with when one of them broke; below 0: they
 *   go apart
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_get_speed_after (const LrgStrike *self);

/**
 * lrg_strike_get_time:
 * @self: an #LrgStrike
 *
 * Returns: s, about how long it took
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_get_time (const LrgStrike *self);

/**
 * lrg_strike_get_radius:
 * @self: an #LrgStrike
 *
 * Returns: m of the face they touched with in the end
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strike_get_radius (const LrgStrike *self);

/**
 * lrg_strike_is_broken:
 * @self: an #LrgStrike
 * @side: 0 the first, 1 the second
 *
 * Returns: whether it bears nothing any more: it fell to pieces, tore open, snapped, or
 *   was laid flat
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strike_is_broken (const LrgStrike *self,
                               guint            side);

/**
 * lrg_strike_get_n_ways:
 * @self: an #LrgStrike
 *
 * Returns: how many ways there were for the two to give, whether they did or not
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_strike_get_n_ways (const LrgStrike *self);

/**
 * lrg_strike_get_way:
 * @self: an #LrgStrike
 * @index: from 0
 *
 * Returns: (transfer none) (nullable): one of them, %NULL past the last
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgStrikeWay * lrg_strike_get_way (const LrgStrike *self,
                                         guint            index);

/**
 * lrg_strike_find_way:
 * @self: an #LrgStrike
 * @side: 0 the first, 1 the second
 * @name: (nullable): which one; %NULL: the one that took most
 *
 * Returns: (transfer none) (nullable): how that side gave, %NULL when it did not
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgStrikeWay * lrg_strike_find_way (const LrgStrike *self,
                                          guint            side,
                                          const gchar     *name);

/**
 * lrg_strike_fill_mark:
 * @self: an #LrgStrike
 * @side: 0 the first, 1 the second
 * @mark: (out caller-allocates): what it left on that one
 *
 * What one of the two looks like after it, as an #LrgFailureSheet keeps it.  What came
 * is there the other one, with the mass that counts for both.
 *
 * Returns: %FALSE when it left nothing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strike_fill_mark (const LrgStrike *self,
                               guint            side,
                               LrgFailureMark  *mark);

G_END_DECLS
