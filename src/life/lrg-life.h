/* lrg-life.h - all that lives in a place
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Animals and people as they are apart from any picture: where they are, what they
 * notice, what they need and what they do about it.  life3d has one for a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-outdoors.h"
#include "lrg-scent-field.h"
#include "lrg-species.h"
#include "lrg-warm-body.h"

G_BEGIN_DECLS
typedef struct _LrgRoutine LrgRoutine;
G_END_DECLS

G_BEGIN_DECLS

/**
 * LRG_LIFE_ERROR:
 *
 * Errors of #LrgLife, of #LrgLifeError.
 *
 * Since: 0.43
 */
#define LRG_LIFE_ERROR (lrg_life_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_life_error_quark (void);

/**
 * LrgLifeError:
 * @LRG_LIFE_ERROR_NAME: there is one of that name already, or it is no name
 * @LRG_LIFE_ERROR_SPECIES: there is no such species
 * @LRG_LIFE_ERROR_VALUE: a place or a number that cannot be
 * @LRG_LIFE_ERROR_FULL: it holds no more
 * @LRG_LIFE_ERROR_STATE: a saved state that is none, or of a level with other species
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_LIFE_ERROR_NAME,
	LRG_LIFE_ERROR_SPECIES,
	LRG_LIFE_ERROR_VALUE,
	LRG_LIFE_ERROR_FULL,
	LRG_LIFE_ERROR_STATE
} LrgLifeError;

LRG_AVAILABLE_IN_ALL
GType lrg_life_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIFE_ERROR (lrg_life_error_get_type ())

/**
 * LRG_LIFE_MOST:
 *
 * How many creatures there can be at once, and how many places.
 *
 * Since: 0.43
 */
#define LRG_LIFE_MOST (16384)

/**
 * LrgLifeNeed:
 * @LRG_LIFE_NEED_FOOD: hunger
 * @LRG_LIFE_NEED_WATER: thirst
 * @LRG_LIFE_NEED_SLEEP: it is tired
 * @LRG_LIFE_NEED_WARMTH: it freezes, or it is too hot
 * @LRG_LIFE_NEED_SAFETY: it is afraid, or hurt
 * @LRG_LIFE_NEED_COMPANY: its like are far away
 * @LRG_LIFE_NEED_DUTY: something is to be done at this hour
 *
 * What moves a creature.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_LIFE_NEED_FOOD,
	LRG_LIFE_NEED_WATER,
	LRG_LIFE_NEED_SLEEP,
	LRG_LIFE_NEED_WARMTH,
	LRG_LIFE_NEED_SAFETY,
	LRG_LIFE_NEED_COMPANY,
	LRG_LIFE_NEED_DUTY
} LrgLifeNeed;

/**
 * LRG_LIFE_N_NEEDS:
 *
 * How many needs there are.
 *
 * Since: 0.43
 */
#define LRG_LIFE_N_NEEDS (7)

LRG_AVAILABLE_IN_ALL
GType lrg_life_need_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIFE_NEED (lrg_life_need_get_type ())

/**
 * LrgLifeAction:
 * @LRG_LIFE_ACTION_STAND: nothing much
 * @LRG_LIFE_ACTION_WANDER: goes about, or looks for something it needs
 * @LRG_LIFE_ACTION_EAT: goes to food and eats
 * @LRG_LIFE_ACTION_DRINK: goes to water and drinks
 * @LRG_LIFE_ACTION_SLEEP: goes to where it sleeps, and sleeps
 * @LRG_LIFE_ACTION_SHELTER: goes out of the rain, the wind or the sun
 * @LRG_LIFE_ACTION_WATCH: stands still and looks at what it noticed
 * @LRG_LIFE_ACTION_FLEE: runs away
 * @LRG_LIFE_ACTION_HIDE: hurt or out of breath it keeps low
 * @LRG_LIFE_ACTION_JOIN: goes to its like
 * @LRG_LIFE_ACTION_HUNT: goes after prey
 * @LRG_LIFE_ACTION_WORK: goes about its duty
 * @LRG_LIFE_ACTION_GO: goes where it was told to
 *
 * What a creature does.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_LIFE_ACTION_STAND,
	LRG_LIFE_ACTION_WANDER,
	LRG_LIFE_ACTION_EAT,
	LRG_LIFE_ACTION_DRINK,
	LRG_LIFE_ACTION_SLEEP,
	LRG_LIFE_ACTION_SHELTER,
	LRG_LIFE_ACTION_WATCH,
	LRG_LIFE_ACTION_FLEE,
	LRG_LIFE_ACTION_HIDE,
	LRG_LIFE_ACTION_JOIN,
	LRG_LIFE_ACTION_HUNT,
	LRG_LIFE_ACTION_WORK,
	LRG_LIFE_ACTION_GO
} LrgLifeAction;

LRG_AVAILABLE_IN_ALL
GType lrg_life_action_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIFE_ACTION (lrg_life_action_get_type ())

/**
 * LrgLifeSense:
 * @LRG_LIFE_SENSE_NONE: it only remembers
 * @LRG_LIFE_SENSE_SIGHT: it sees it
 * @LRG_LIFE_SENSE_HEARING: it hears it
 * @LRG_LIFE_SENSE_SMELL: it smells it
 * @LRG_LIFE_SENSE_TOUCH: it felt it: a bite, a shock
 * @LRG_LIFE_SENSE_WORD: others told it, or it saw them run
 *
 * How a creature knows of something.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_LIFE_SENSE_NONE    = 0,
	LRG_LIFE_SENSE_SIGHT   = 1 << 0,
	LRG_LIFE_SENSE_HEARING = 1 << 1,
	LRG_LIFE_SENSE_SMELL   = 1 << 2,
	LRG_LIFE_SENSE_TOUCH   = 1 << 3,
	LRG_LIFE_SENSE_WORD    = 1 << 4
} LrgLifeSense;

LRG_AVAILABLE_IN_ALL
GType lrg_life_sense_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIFE_SENSE (lrg_life_sense_get_type ())

typedef struct _LrgLifePercept LrgLifePercept;

/**
 * LrgLifePercept:
 * @who: the creature that it is, or 0
 * @kind: a species, or what a game called it: "fire", "shot"
 * @how: how it knows
 * @position: (array fixed-size=3): where it thinks it is
 * @certainty: how sure it is, 0 to 1
 * @fear: how much it fears it there, 0 to 1
 * @age: seconds since it last noticed it
 *
 * Something that a creature has noticed.
 *
 * Since: 0.43
 */
struct _LrgLifePercept
{
	guint         who;
	const gchar  *kind;
	LrgLifeSense  how;
	gdouble       position[3];
	gdouble       certainty;
	gdouble       fear;
	gdouble       age;
};

typedef struct _LrgLifeMemory LrgLifeMemory;

/**
 * LrgLifeMemory:
 * @kind: what it was: a species, the kind of a place, or a game's own word as "robbery"
 * @who: the creature or thing that it was, or 0
 * @place: the place that it was, or 0
 * @position: (array fixed-size=3): where that was
 * @strength: how well it remembers, 0 to 1
 * @age: hours of the game since then
 * @told: whether it only heard of it
 *
 * Something that a creature remembers.
 *
 * Since: 0.43
 */
struct _LrgLifeMemory
{
	const gchar *kind;
	guint        who;
	guint        place;
	gdouble      position[3];
	gdouble      strength;
	gdouble      age;
	gboolean     told;
};

typedef struct _LrgLifeTie LrgLifeTie;

/**
 * LrgLifeTie:
 * @who: a creature or a thing, as a player is
 * @opinion: what it thinks of it: -1 a grudge, 1 a friend
 *
 * Since: 0.43
 */
struct _LrgLifeTie
{
	guint   who;
	gdouble opinion;
};

typedef struct _LrgLifePlace LrgLifePlace;

/**
 * LrgLifePlace:
 * @kind: what is there: "water", a food as "grass", "bed", "shelter", "work" or a game's own
 * @position: (array fixed-size=3): its middle
 * @radius: how large it is, m
 * @seats: how many can use it at once, 0 for any number
 * @amount: how much there is of it, kg; below 0 for no end
 * @most: how much there can be, kg
 * @grows: how much comes back in a day, kg
 * @owner: (nullable): the only creature or species that may use it, by name
 * @name: (nullable): what it is called, as "Tom's oven"; a routine may ask for it by that
 *
 * A place that is good for something.
 *
 * Since: 0.43
 */
struct _LrgLifePlace
{
	const gchar *kind;
	gdouble      position[3];
	gdouble      radius;
	guint        seats;
	gdouble      amount;
	gdouble      most;
	gdouble      grows;
	const gchar *owner;
	const gchar *name;
};

typedef struct _LrgLifeReading LrgLifeReading;

/**
 * LrgLifeReading:
 * @species: what it is
 * @name: what it is called
 * @position: (array fixed-size=3): where its feet are
 * @velocity: (array fixed-size=3): m/s
 * @heading: (array fixed-size=3): where it looks, 1 long and level
 * @needs: (array fixed-size=7): how urgent each #LrgLifeNeed is, 0 to 1
 * @need: the #LrgLifeNeed that it does something about
 * @action: what it does
 * @busy: whether it has got to where it wanted: it eats, drinks or sleeps
 * @goal: (array fixed-size=3): where it wants to go
 * @pace: how fast it wants to go there, m/s; 0 when it wants to stay
 * @target: the creature it is after or runs from, or 0
 * @place: the place it wants to use, or 0
 * @herd: whom it follows; its own number when it leads a herd or is alone
 * @routine: (nullable): the name of its #LrgRoutine
 * @task: (nullable): what its routine has it do now; %NULL while it does what it needs
 * @alive: whether it lives
 * @health: 1 when it is well, 0 when it is dead
 * @breath: 1 when it is rested, 0 when it cannot run any further
 * @unfed: hours since it was full
 * @undrunk: hours since it had drunk enough
 * @warmth: how warm it is
 * @there: what it is like where it is
 *
 * How it is with one creature.
 *
 * Since: 0.43
 */
struct _LrgLifeReading
{
	const gchar   *species;
	const gchar   *name;
	gdouble        position[3];
	gdouble        velocity[3];
	gdouble        heading[3];
	gdouble        needs[LRG_LIFE_N_NEEDS];
	LrgLifeNeed    need;
	LrgLifeAction  action;
	gboolean       busy;
	gdouble        goal[3];
	gdouble        pace;
	guint          target;
	guint          place;
	guint          herd;
	const gchar   *routine;
	const gchar   *task;
	gboolean       alive;
	gdouble        health;
	gdouble        breath;
	gdouble        unfed;
	gdouble        undrunk;
	LrgWarmth      warmth;
	LrgConditions  there;
};

#define LRG_TYPE_LIFE (lrg_life_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLife, lrg_life, LRG, LIFE, GObject)

/**
 * lrg_life_new:
 * @outdoors: (nullable): the weather and the time, or %NULL for a mild day of its own
 *
 * It is an #LrgSimStateful and an #LrgSaveable, with the clock of @outdoors in it.
 *
 * Returns: (transfer full): a new #LrgLife without any creatures
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLife * lrg_life_new (LrgOutdoors *outdoors);

/**
 * lrg_life_get_outdoors:
 * @self: an #LrgLife
 *
 * Returns: (transfer none): its weather, and with that its clock
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgOutdoors * lrg_life_get_outdoors (LrgLife *self);

/**
 * lrg_life_get_scent:
 * @self: an #LrgLife
 *
 * Returns: (transfer none): what smells there; a channel is lrg_life_find_kind()
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgScentField * lrg_life_get_scent (LrgLife *self);

/**
 * lrg_life_set_seed:
 * @self: an #LrgLife
 * @seed: whatever is left to chance goes by it
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_set_seed (LrgLife *self,
                        guint32  seed);

/**
 * LrgLifeLightFunc:
 * @point: (array fixed-size=3): a place
 * @user_data: the data given to lrg_life_set_light()
 *
 * How bright lamps make it there.  It must say the same for the same place while nothing
 * has changed.
 *
 * Returns: 0 for not at all, 1 for as bright as day to an eye
 *
 * Since: 0.43
 */
typedef gdouble (*LrgLifeLightFunc) (const gdouble *point,
                                     gpointer       user_data);

/**
 * lrg_life_set_light:
 * @self: an #LrgLife
 * @light: (nullable) (scope notified) (closure user_data) (destroy destroy): how bright
 *   lamps make a place, or %NULL for no lamps
 * @user_data: data for @light
 * @destroy: (nullable): frees @user_data
 *
 * Who stands in the light of a lamp at night is seen as far away as by day.  It is asked
 * only when the sun does not do.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_set_light (LrgLife          *self,
                         LrgLifeLightFunc  light,
                         gpointer          user_data,
                         GDestroyNotify    destroy);

/**
 * lrg_life_set_look:
 * @self: an #LrgLife
 * @look: (nullable) (scope notified) (closure user_data) (destroy destroy): finds what
 *   is in the way of eyes, noses, wind and rain, or %NULL for open land
 * @user_data: data for @look
 * @destroy: (nullable): frees @user_data
 *
 * Sets it for its weather and its scent too.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_set_look (LrgLife        *self,
                        LrgLookFunc     look,
                        gpointer        user_data,
                        GDestroyNotify  destroy);

/**
 * lrg_life_set_eyes:
 * @self: an #LrgLife
 * @points: (nullable) (array length=n_numbers): where players are: x, y and z of each
 * @n_numbers: how many numbers these are: three for each player, up to 192
 *
 * Creatures within 100 m of one think four times a second, up to 400 m once a second and
 * beyond every four seconds.  Without any, all are near.  Peers of a match have to set the
 * same.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_set_eyes (LrgLife       *self,
                        const gdouble *points,
                        guint          n_numbers);

/**
 * lrg_life_add_species:
 * @self: an #LrgLife
 * @species: a kind of creature
 * @error: (nullable): return location for a #GError
 *
 * All peers and all saves have to have the same ones in the same order.
 *
 * Returns: %FALSE with %LRG_LIFE_ERROR_NAME when it has another one of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_add_species (LrgLife     *self,
                               LrgSpecies  *species,
                               GError     **error);

/**
 * lrg_life_get_species:
 * @self: an #LrgLife
 * @name: what it is called
 *
 * Returns: (transfer none) (nullable): it, or %NULL when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgSpecies * lrg_life_get_species (LrgLife     *self,
                                   const gchar *name);

/**
 * lrg_life_find_kind:
 * @self: an #LrgLife
 * @kind: the name of a species, or of anything that was noticed, smelled or eaten
 *
 * Returns: its number, from 1 on; a new one gets one
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_find_kind (LrgLife     *self,
                          const gchar *kind);

/**
 * lrg_life_add:
 * @self: an #LrgLife
 * @species: what it is
 * @name: (nullable): what it is called; %NULL for one that has no name
 * @position: (array fixed-size=3): where its feet are
 * @error: (nullable): return location for a #GError
 *
 * Returns: its number, which no other ever gets; 0 with %LRG_LIFE_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_add (LrgLife        *self,
                    const gchar    *species,
                    const gchar    *name,
                    const gdouble  *position,
                    GError        **error);

/**
 * lrg_life_remove:
 * @self: an #LrgLife
 * @id: a creature
 *
 * Takes it out, dead or alive, with its scent and its trail.
 *
 * Returns: whether it was there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_remove (LrgLife *self,
                          guint    id);

/**
 * lrg_life_send_away:
 * @self: an #LrgLife
 * @id: a creature
 *
 * It is somewhere else from now on: in another town, or far off with its herd.  It takes no
 * time and nobody meets it, but it keeps its number, its name, its wounds, and what it
 * remembers, and others remember it.
 *
 * Returns: %FALSE for no such creature or a dead one
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_send_away (LrgLife *self,
                             guint    id);

/**
 * lrg_life_call_back:
 * @self: an #LrgLife
 * @id: a creature that is away
 * @position: (array fixed-size=3): where it turns up
 *
 * It has eaten and slept where it was, and has forgotten as much as in the time that went by.
 *
 * Returns: %FALSE when no such creature is away, for a place that is none, or when there are
 *   %LRG_LIFE_MOST already
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_call_back (LrgLife       *self,
                             guint          id,
                             const gdouble *position);

/**
 * lrg_life_is_away:
 * @self: an #LrgLife
 * @id: a creature
 *
 * Returns: whether lrg_life_send_away() has sent it off and it is not back
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_is_away (LrgLife *self,
                           guint    id);

/**
 * lrg_life_find:
 * @self: an #LrgLife
 * @name: what it is called
 *
 * Returns: its number, also when it is away; 0 when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_find (LrgLife     *self,
                     const gchar *name);

/**
 * lrg_life_list:
 * @self: an #LrgLife
 *
 * Returns: (transfer full) (element-type guint): the numbers of all, in the order in which
 *   they came
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_life_list (LrgLife *self);

/**
 * lrg_life_list_herd:
 * @self: an #LrgLife
 * @id: a creature
 *
 * Those who go together with @id, itself among them.  Nobody goes with the dead.
 *
 * Returns: (transfer full) (element-type guint): their numbers, in the order they came
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_life_list_herd (LrgLife *self,
                             guint    id);

/**
 * lrg_life_count:
 * @self: an #LrgLife
 * @species: (nullable): of which, or %NULL for all
 *
 * Returns: how many are alive
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_count (LrgLife     *self,
                      const gchar *species);

/**
 * lrg_life_read:
 * @self: an #LrgLife
 * @id: a creature
 * @out: (out caller-allocates): how it is with it; its texts are good until it is removed
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_read (LrgLife        *self,
                        guint           id,
                        LrgLifeReading *out);

/**
 * lrg_life_put:
 * @self: an #LrgLife
 * @id: a creature
 * @position: (array fixed-size=3): where its feet are now
 * @velocity: (nullable) (array fixed-size=3): m/s, or %NULL for 0
 * @heading: (nullable) (array fixed-size=3): where it looks, or %NULL for the way it goes
 *
 * For whoever moves it: from then on it is moved by nobody else, and
 * lrg_life_read() says where it wants to go.  One that nobody puts goes by itself, in a
 * straight line over level ground.
 *
 * Returns: %FALSE when there is none, or for no place
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_put (LrgLife       *self,
                       guint          id,
                       const gdouble *position,
                       const gdouble *velocity,
                       const gdouble *heading);

/**
 * lrg_life_set_water:
 * @self: an #LrgLife
 * @id: a creature
 * @share: how much of it is under water, 0 to 1
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_set_water (LrgLife *self,
                         guint    id,
                         gdouble  share);

/**
 * lrg_life_set_need:
 * @self: an #LrgLife
 * @id: a creature
 * @need: %LRG_LIFE_NEED_FOOD, %LRG_LIFE_NEED_WATER or %LRG_LIFE_NEED_SLEEP
 * @hours: since it was full, had drunk, or how many it lacks of sleep; 0 or more
 *
 * Returns: %FALSE for no such creature, another need or a bad number
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_set_need (LrgLife     *self,
                            guint        id,
                            LrgLifeNeed  need,
                            gdouble      hours);

/**
 * lrg_life_hurt:
 * @self: an #LrgLife
 * @id: a creature
 * @share: how much of its health it loses; below 0 heals it
 * @kind: (nullable): what did it, which it fears from then on; "wolf", "shock"
 * @who: the creature that did it, or 0
 * @from: (nullable) (array fixed-size=3): where that came from
 *
 * A hurt creature limps: at half its health it goes half as fast.
 *
 * Returns: whether it still lives
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_hurt (LrgLife       *self,
                        guint          id,
                        gdouble        share,
                        const gchar   *kind,
                        guint          who,
                        const gdouble *from);

/**
 * lrg_life_send:
 * @self: an #LrgLife
 * @id: a creature
 * @goal: (nullable) (array fixed-size=3): where it is to go; %NULL lets it go
 * @pace: how fast, m/s; 0 for a walk
 *
 * It goes there unless it has to flee, and stays there until it is let go.  A species whose
 * number `shy` is 0 does not flee from anything while it is sent (since 0.56).
 *
 * Returns: %FALSE when there is none, or for no place
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_send (LrgLife       *self,
                        guint          id,
                        const gdouble *goal,
                        gdouble        pace);

/**
 * lrg_life_get_memories:
 * @self: an #LrgLife
 * @id: a creature
 * @out: (out caller-allocates) (array length=most): what it remembers, the best first
 * @most: how many fit
 *
 * Returns: how many there are, up to 16
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_get_memories (LrgLife       *self,
                             guint          id,
                             LrgLifeMemory *out,
                             guint          most);

/**
 * lrg_life_remember:
 * @self: an #LrgLife
 * @id: a creature
 * @kind: what happened: a word of the game, or something that it fears
 * @who: the creature or thing that did it, or 0
 * @position: (array fixed-size=3): where
 * @strength: how much it matters, above 0.05 and up to 1
 *
 * It tells it to others when its kind talks.  Where something was that it fears it does
 * not like to go.
 *
 * Returns: %FALSE for no such creature, a dead one or one that remembers nothing, and bad
 *   numbers
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_remember (LrgLife       *self,
                            guint          id,
                            const gchar   *kind,
                            guint          who,
                            const gdouble *position,
                            gdouble        strength);

/**
 * lrg_life_get_ties:
 * @self: an #LrgLife
 * @id: a creature
 * @out: (out caller-allocates) (array length=most): whom it knows, those that matter most
 *   first
 * @most: how many fit
 *
 * Returns: how many there are, up to 8
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_get_ties (LrgLife    *self,
                         guint       id,
                         LrgLifeTie *out,
                         guint       most);

/**
 * lrg_life_get_opinion:
 * @self: an #LrgLife
 * @id: a creature
 * @who: another one, or a thing
 *
 * Returns: what it thinks of that one, -1 to 1; 0 for a stranger
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_life_get_opinion (LrgLife *self,
                              guint    id,
                              guint    who);

/**
 * lrg_life_change_opinion:
 * @self: an #LrgLife
 * @id: a creature
 * @who: another one, or a thing: the player who feeds it
 * @by: how much better or worse it thinks of that one now, -2 to 2
 *
 * A friend is feared less than others of its kind, and one with whom it has a grudge more.
 *
 * Returns: %FALSE for no such creature, a dead one or one that remembers nothing, and bad
 *   numbers
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_change_opinion (LrgLife *self,
                                  guint    id,
                                  guint    who,
                                  gdouble  by);

/**
 * lrg_life_forget:
 * @self: an #LrgLife
 * @id: a creature
 *
 * It forgets all: what it remembers, whom it knows, and what it has learned to fear.
 *
 * Returns: %FALSE for no such creature
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_forget (LrgLife *self,
                          guint    id);

/**
 * lrg_life_explain:
 * @self: an #LrgLife
 * @id: a creature
 *
 * Says in a sentence without a subject what a creature does and why, for tools and for
 * those who make levels: "runs away from a wolf, smelled 35 m away (fear 0.62)".  The text
 * is for people and may change; programs ask lrg_life_read().
 *
 * Returns: (transfer full) (nullable): the sentence, or %NULL for no such creature
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_life_explain (LrgLife *self,
                          guint    id);

/**
 * lrg_life_get_percepts:
 * @self: an #LrgLife
 * @id: a creature
 * @out: (out caller-allocates) (array length=most): what it has noticed, what it fears most
 *   first
 * @most: how many fit
 *
 * Returns: how many there are, up to 16
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_get_percepts (LrgLife        *self,
                             guint           id,
                             LrgLifePercept *out,
                             guint           most);

/**
 * lrg_life_make_noise:
 * @self: an #LrgLife
 * @kind: what it sounds like: "shot", "thunder", a species that calls
 * @who: the creature that made it, or 0
 * @position: (array fixed-size=3): where
 * @loudness: dB, 1 m away: 60 for speech, 90 for a shout, 160 for a rifle
 *
 * Whoever hears it notices it in the next step.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_make_noise (LrgLife       *self,
                          const gchar   *kind,
                          guint          who,
                          const gdouble *position,
                          gdouble        loudness);

/**
 * lrg_life_show:
 * @self: an #LrgLife
 * @kind: what it looks like: "flash", "lamp-out"
 * @position: (array fixed-size=3): where
 * @size: how large it is, m
 *
 * Something to be seen for a moment.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_show (LrgLife       *self,
                    const gchar   *kind,
                    const gdouble *position,
                    gdouble        size);

/**
 * lrg_life_set_thing:
 * @self: an #LrgLife
 * @id: one that there is, or 0 for a new one
 * @kind: what it is: "fire", "gas", "live-wire"; a species for a player
 * @position: (array fixed-size=3): where
 * @size: how large it is, m; more than 0
 * @loudness: how loud it is 1 m away, dB; 0 for silent
 * @scent: how much it smells, by a deer; 0 for not
 *
 * Something that lasts and that creatures notice, but that is none of them: a fire, a
 * player.
 *
 * Returns: its number, 0 when that cannot be
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_set_thing (LrgLife       *self,
                          guint          id,
                          const gchar   *kind,
                          const gdouble *position,
                          gdouble        size,
                          gdouble        loudness,
                          gdouble        scent);

/**
 * lrg_life_remove_thing:
 * @self: an #LrgLife
 * @id: from lrg_life_set_thing()
 *
 * Returns: whether it was there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_remove_thing (LrgLife *self,
                                guint    id);

/**
 * lrg_life_place_init:
 * @self: (out caller-allocates): what to fill
 * @kind: what is there
 * @position: (array fixed-size=3): its middle
 *
 * A place of 2 m for any number, whose amount has no end.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_place_init (LrgLifePlace  *self,
                          const gchar   *kind,
                          const gdouble *position);

/**
 * lrg_life_add_place:
 * @self: an #LrgLife
 * @place: what is there
 * @error: (nullable): return location for a #GError
 *
 * Returns: its number, 0 with %LRG_LIFE_ERROR_VALUE or %LRG_LIFE_ERROR_FULL
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_add_place (LrgLife             *self,
                          const LrgLifePlace  *place,
                          GError             **error);

/**
 * lrg_life_remove_place:
 * @self: an #LrgLife
 * @id: a place
 *
 * Whoever is there has to find another one.
 *
 * Returns: whether it was there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_remove_place (LrgLife *self,
                                guint    id);

/**
 * lrg_life_get_place:
 * @self: an #LrgLife
 * @id: a place
 * @out: (out caller-allocates): what is there now; its texts are good until it is removed
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_get_place (LrgLife      *self,
                             guint         id,
                             LrgLifePlace *out);

/**
 * lrg_life_find_place:
 * @self: an #LrgLife
 * @name: what a place is called
 *
 * Returns: the number of the first of that name, or 0
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_find_place (LrgLife     *self,
                           const gchar *name);

/**
 * lrg_life_move_place:
 * @self: an #LrgLife
 * @id: a place
 * @position: (array fixed-size=3): where its middle is now
 *
 * Returns: %FALSE for no such place or position
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_move_place (LrgLife       *self,
                              guint          id,
                              const gdouble *position);

/**
 * lrg_life_list_places:
 * @self: an #LrgLife
 *
 * Returns: (transfer full) (element-type guint): the numbers of all places
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_life_list_places (LrgLife *self);

/**
 * lrg_life_refuse_place:
 * @self: an #LrgLife
 * @id: a creature
 * @place: a place
 * @hours: for how long
 *
 * It could not get there, as the door is locked: it leaves that place alone for a while and
 * looks for another.  It keeps four such places in mind.
 *
 * Returns: %FALSE for no such creature or place, or a bad number
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_refuse_place (LrgLife *self,
                                guint    id,
                                guint    place,
                                gdouble  hours);

/**
 * lrg_life_add_routine:
 * @self: an #LrgLife
 * @routine: what somebody does all day
 * @error: (nullable): return location for a #GError
 *
 * Adding the same one again does nothing.  A state of this life can only be loaded where
 * the same routines were added in the same order.
 *
 * Returns: %FALSE with %LRG_LIFE_ERROR_NAME when there is another one of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_add_routine (LrgLife     *self,
                               LrgRoutine  *routine,
                               GError     **error);

/**
 * lrg_life_set_routine:
 * @self: an #LrgLife
 * @id: a creature
 * @routine: (nullable): the name of a routine that was added, or %NULL for none
 *
 * Who has a routine follows no herd.
 *
 * Returns: %FALSE for no such creature or routine
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_set_routine (LrgLife     *self,
                               guint        id,
                               const gchar *routine);

/**
 * lrg_life_count_users:
 * @self: an #LrgLife
 * @id: a place
 *
 * Returns: how many have it for themselves now, or are on their way there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_count_users (LrgLife *self,
                            guint    id);

/**
 * lrg_life_step:
 * @self: an #LrgLife
 * @dt: seconds that go by, above 0 to 1; always the same
 *
 * The clock goes on, all look, listen and smell when it is their turn, make up their minds
 * and go.  Signals come at the end.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_step (LrgLife *self,
                    gdouble  dt);

G_END_DECLS
