/* lrg-condition-store.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionStore: what a world remembers of its things: finely where somebody
 * looks, in a few bytes where nobody does, not at all where nothing happened; saved,
 * and sent to other players.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-condition.h"

G_BEGIN_DECLS

typedef struct _LrgConditionThing LrgConditionThing;

/**
 * LrgConditionThing:
 * @surface: (nullable): its shape
 * @area: of its surface without @surface, m2
 * @traits: what it is made of
 * @place: a number from lrg_condition_store_add_place()
 * @shelter: share of the rain that is kept off it, 0 .. 1
 * @position: (array fixed-size=3): in the world, m
 * @born: since when it is there, s: it was new then
 * @settings: (nullable): its own numbers and kinds, when they are not those of the store
 * @owner: (nullable): what the parts are asked for: its #LrgEntity3D, or the
 *   #LrgWorld3D it is in; %NULL for what the game as a whole says
 *
 * What a level tells of a thing.  It is not saved: the level knows it.
 *
 * Since: 0.38
 */
struct _LrgConditionThing
{
	LrgConditionSurface *surface;
	gdouble              area;
	LrgConditionTraits   traits;
	guint                place;
	gdouble              shelter;
	gfloat               position[3];
	gdouble              born;
	LrgConditionSettings *settings;
	GObject              *owner;
};

typedef struct _LrgConditionStats LrgConditionStats;

/**
 * LrgConditionStats:
 * @things: how many there are
 * @awake: how many are worked out because somebody is near
 * @remembered: of how many something is kept
 * @thing_bytes: for all things that are there
 * @awake_bytes: for those that are awake
 * @memory_bytes: for what is remembered: what the budget is for
 * @place_bytes: for what the places were like
 * @spots: how many were worked out in the last update
 * @coarsened: how often something was kept more coarsely for the budget
 * @forgotten: how often something was given up for the budget
 * @explained: how often something was let go, because time had made it what it would
 *   have been anyway
 *
 * Since: 0.38
 */
struct _LrgConditionStats
{
	guint   things;
	guint   awake;
	guint   remembered;
	gsize   thing_bytes;
	gsize   awake_bytes;
	gsize   memory_bytes;
	gsize   place_bytes;
	guint   spots;
	guint64 coarsened;
	guint64 forgotten;
	guint64 explained;
};

#define LRG_TYPE_CONDITION_STORE (lrg_condition_store_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionStore, lrg_condition_store, LRG, CONDITION_STORE, GObject)

/**
 * lrg_condition_store_new:
 * @kinds: what can be said of things
 * @time: s, now
 *
 * An empty world.  Place 0 is there: mild dry air.
 *
 * Returns: (transfer full): a new #LrgConditionStore
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionStore * lrg_condition_store_new (LrgConditionKinds *kinds,
                                             gdouble            time);

/**
 * lrg_condition_store_get_kinds:
 * @self: an #LrgConditionStore
 *
 * Returns: (transfer none): the kinds it was made with
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionKinds * lrg_condition_store_get_kinds (LrgConditionStore *self);

/**
 * lrg_condition_store_set_settings:
 * @self: an #LrgConditionStore
 * @settings: (nullable): numbers and kinds, for example those of the project; %NULL
 *   for the usual ones
 *
 * How things are remembered.  Whether they are is for #LrgSubstanceParts to say:
 * lrg_condition_store_add() takes a thing only when "soaking", "decay", "heat" or
 * "breaking" is on for it, and of what happens to it only what belongs to those that
 * are.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_set_settings (LrgConditionStore    *self,
                                       LrgConditionSettings *settings);

/**
 * lrg_condition_store_get_settings:
 * @self: an #LrgConditionStore
 *
 * Returns: (transfer none) (nullable): what was set
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSettings * lrg_condition_store_get_settings (LrgConditionStore *self);

/**
 * lrg_condition_store_set_budget:
 * @self: an #LrgConditionStore
 * @bytes: most that is remembered, 4 MiB at first
 * @spots: most spots worked out in one update, 65536 at first.  What has to wait is
 *   late, not wrong
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_set_budget (LrgConditionStore *self,
                                     gsize              bytes,
                                     guint              spots);

/**
 * lrg_condition_store_add_place:
 * @self: an #LrgConditionStore
 *
 * A place with weather of its own: the open, a room, a cellar.
 *
 * Returns: its number; at most 65535
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_store_add_place (LrgConditionStore *self);

/**
 * lrg_condition_store_get_history:
 * @self: an #LrgConditionStore
 * @place: a place
 *
 * Returns: (transfer none) (nullable): what it was like there, %NULL for no place
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgConditionHistory * lrg_condition_store_get_history (LrgConditionStore *self,
                                                       guint              place);

/**
 * lrg_condition_store_set_weather:
 * @self: an #LrgConditionStore
 * @place: a place
 * @weather: what it is like there from now on
 *
 * Call it when it changes.  The host's is sent to the others.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_set_weather (LrgConditionStore         *self,
                                      guint                      place,
                                      const LrgConditionWeather *weather);

/**
 * lrg_condition_store_add:
 * @self: an #LrgConditionStore
 * @id: its number, the same in each run and for each player
 * @thing: what it is
 *
 * Tells of a thing, when its part of the level is loaded.  If something is remembered
 * of it, it has that again.  A thing that is there already is changed: moved, or put
 * into another place.
 *
 * A thing for which no part is on is not taken, and one that is there goes; add it
 * again when that has changed.  Things without an owner notice by themselves when the
 * game switches something on or off.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_add (LrgConditionStore       *self,
                              guint32                  id,
                              const LrgConditionThing *thing);

/**
 * lrg_condition_store_move:
 * @self: an #LrgConditionStore
 * @id: its number
 * @position: (array fixed-size=3): where it is now, in the world
 *
 * For things that move about in one place: only where the players are nearest to.  When
 * it comes to another place call lrg_condition_store_add().
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_move (LrgConditionStore *self,
                               guint32            id,
                               const gfloat      *position);

/**
 * lrg_condition_store_set_pose:
 * @self: an #LrgConditionStore
 * @id: its number
 * @matrices: (nullable) (array): sixteen numbers for each part, see
 *   lrg_condition_set_pose()
 * @n_parts: how many parts
 * @gravity: (nullable) (array fixed-size=3): m/s2, (0, -9.81, 0) without
 *
 * Says how a thing is held, so that water on it finds its way down.  Things nobody says
 * this of are as they were made.  Call it as often as you like: it costs a copy, and
 * something only when there is water on it.  A pose is not saved and not sent: each
 * player knows where things are.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_set_pose (LrgConditionStore *self,
                                   guint32            id,
                                   const gfloat      *matrices,
                                   guint              n_parts,
                                   const gfloat      *gravity);

/**
 * lrg_condition_store_remove:
 * @self: an #LrgConditionStore
 * @id: a thing
 * @forget: %FALSE when only its part of the level goes and will be back; %TRUE when
 *   it is no more
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_remove (LrgConditionStore *self,
                                 guint32            id,
                                 gboolean           forget);

/**
 * lrg_condition_store_set_keep:
 * @self: an #LrgConditionStore
 * @id: a thing something is remembered of
 * @keep: whether the budget must leave it alone: the knife with the blood on it
 *
 * Returns: %FALSE when nothing is remembered of it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_store_set_keep (LrgConditionStore *self,
                                       guint32            id,
                                       gboolean           keep);

/**
 * lrg_condition_store_update:
 * @self: an #LrgConditionStore
 * @time: s, now
 * @eyes: (array length=n_floats): x, y and z of each player
 * @n_floats: three times the number of players
 *
 * Lets time go on, once a frame.  What is near is worked out, what is not is left as
 * it was with the time it was so.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_update (LrgConditionStore *self,
                                 gdouble            time,
                                 const gfloat      *eyes,
                                 gsize              n_floats);

/**
 * lrg_condition_store_look:
 * @self: an #LrgConditionStore
 * @id: a thing
 *
 * What it is like now.  A thing that slept is worked out in one step.  To look
 * changes nothing: how often and when somebody does makes no difference later.
 *
 * Returns: (transfer none) (nullable): its condition until the next call to the
 *   store; %NULL when there is no such thing.  Do not change it: use
 *   lrg_condition_store_happen() and its like
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgCondition * lrg_condition_store_look (LrgConditionStore *self,
                                               guint32            id);

/**
 * lrg_condition_store_get_fade:
 * @self: an #LrgConditionStore
 * @id: a thing
 *
 * How much of the finest detail to show, for lrg_condition_fill_texture(): detail
 * comes and goes slowly.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_store_get_fade (LrgConditionStore *self,
                                      guint32            id);

/**
 * lrg_condition_store_happen:
 * @self: an #LrgConditionStore
 * @id: a thing
 * @channel: a channel
 * @position: (nullable) (array fixed-size=3): where on it, in its own rest pose
 * @radius: m
 * @amount: as with lrg_condition_add()
 *
 * Something happens to a thing, seen or not.
 *
 * Returns: what found room
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_store_happen (LrgConditionStore *self,
                                    guint32            id,
                                    guint              channel,
                                    const gfloat      *position,
                                    gdouble            radius,
                                    gdouble            amount);

/**
 * lrg_condition_store_add_layer:
 * @self: an #LrgConditionStore
 * @id: a thing
 * @kind: a kind of layer
 * @position: (nullable) (array fixed-size=3): where on it
 * @radius: m
 * @amount: kg
 * @wet: 0 .. 1
 *
 * As lrg_condition_add_layer().
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_add_layer (LrgConditionStore *self,
                                    guint32            id,
                                    guint              kind,
                                    const gfloat      *position,
                                    gdouble            radius,
                                    gdouble            amount,
                                    gdouble            wet);

/**
 * lrg_condition_store_wipe:
 * @self: an #LrgConditionStore
 * @id: a thing
 * @position: (nullable) (array fixed-size=3): where on it
 * @radius: m
 * @amount: kg/m2
 *
 * As lrg_condition_wipe().
 *
 * Returns: what came off, kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_store_wipe (LrgConditionStore *self,
                                  guint32            id,
                                  const gfloat      *position,
                                  gdouble            radius,
                                  gdouble            amount);

/**
 * lrg_condition_store_save:
 * @self: an #LrgConditionStore
 *
 * All that is remembered, with the names of the channels and what the places were
 * like.
 *
 * Returns: (transfer full) (nullable): the bytes to put into a save; %NULL when more
 *   is remembered than lrg_condition_store_load() takes, 256 MiB
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_condition_store_save (LrgConditionStore *self);

/**
 * lrg_condition_store_save_async:
 * @self: an #LrgConditionStore
 * @cancellable: (nullable): to stop it
 * @callback: (nullable) (scope async) (closure user_data): called when it is done
 * @user_data: for @callback
 *
 * As lrg_condition_store_save(), but the long part of it, squeezing, is done on another
 * thread.  What is saved is the world as it is now; it can go on at once.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_save_async (LrgConditionStore   *self,
                                     GCancellable        *cancellable,
                                     GAsyncReadyCallback  callback,
                                     gpointer             user_data);

/**
 * lrg_condition_store_save_finish:
 * @self: an #LrgConditionStore
 * @result: what the callback got
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the same bytes lrg_condition_store_save() gives
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_condition_store_save_finish (LrgConditionStore  *self,
                                          GAsyncResult       *result,
                                          GError            **error);

/**
 * lrg_condition_store_load:
 * @self: an #LrgConditionStore
 * @bytes: from lrg_condition_store_save() or lrg_condition_store_write_around()
 * @error: return location for a #GError
 *
 * Takes what was saved instead of what is remembered now.  Things may be added before
 * or after.  Channels are found by name; one that is not known any more is added, so
 * that a mod that is missing for a day loses nothing.  Broken data changes nothing.
 *
 * The time is that of the save from then on.  When a host loads, the next
 * lrg_condition_store_write_news() makes each player forget the world that was and gives
 * him what is around him in this one.
 *
 * Returns: %FALSE with @error set when it cannot be read
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_store_load (LrgConditionStore  *self,
                                   GBytes             *bytes,
                                   GError            **error);

/**
 * lrg_condition_store_write_around:
 * @self: the store of the host
 * @eye: (array fixed-size=3): where a player is
 * @radius: how far to tell of things, m
 * @since: (out) (optional): what he has with this, for
 *   lrg_condition_store_write_news()
 *
 * For a player who joins, or comes to another part of the world:
 * lrg_condition_store_load() reads it at the beginning, lrg_condition_store_apply()
 * later.
 *
 * Returns: (transfer full) (nullable): the bytes to send; %NULL, with a warning, when it
 *   is more than a player takes, 16 MiB
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_condition_store_write_around (LrgConditionStore *self,
                                           const gfloat      *eye,
                                           gdouble            radius,
                                           guint64           *since);

/**
 * lrg_condition_store_write_news:
 * @self: the store of the host
 * @eye: (array fixed-size=3): where the player is
 * @radius: how far to tell of things, m
 * @since: (inout): what the player has had, at first from
 *   lrg_condition_store_write_around(); what he has with this
 *
 * What happened since: splashes, wounds, weather, and a while after each what came
 * out of it, so that who has another result takes that of the host.  Drying, rust
 * and rain everybody works out alone.
 *
 * Returns: (transfer full) (nullable): the bytes to send, reliably and in order;
 *   %NULL when there is nothing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_condition_store_write_news (LrgConditionStore *self,
                                         const gfloat      *eye,
                                         gdouble            radius,
                                         guint64           *since);

/**
 * lrg_condition_store_apply:
 * @self: the store of a player
 * @bytes: from the host
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set when it cannot be read; what came before the broken
 *   part has been taken then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_store_apply (LrgConditionStore  *self,
                                    GBytes             *bytes,
                                    GError            **error);

/**
 * lrg_condition_store_get_stats:
 * @self: an #LrgConditionStore
 * @stats: (out caller-allocates): what it costs
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_store_get_stats (LrgConditionStore *self,
                                    LrgConditionStats *stats);

G_END_DECLS
