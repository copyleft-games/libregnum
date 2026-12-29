/* lrg-life-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgLife share.  Everything that a step changes is in here and is
 * saved; a creature is found by its number, and lists are in the order in which things
 * came, which is the order in which they are served.
 */

#pragma once

#include "lrg-life.h"
#include "lrg-routine.h"
#include "lrg-species-private.h"

G_BEGIN_DECLS

#define LIFE_PERCEPTS 16u
#define LIFE_DREADS   8u
#define LIFE_SHUT     4u
#define LIFE_MEMORIES 16u
#define LIFE_TIES     8u
#define LIFE_EDIBLE   0.6  /* share of a body, a guess */
#define LIFE_ALARMED  0.4  /* so much fear and it runs */

/* Kinds that every life knows, in this order. */
enum
{
	KIND_WATER = 1,
	KIND_BED,
	KIND_SHELTER,
	KIND_WORK,
	KIND_HUNGER,
	KIND_THIRST,
	KIND_COLD,
	KIND_HEAT,
	N_KNOWN_KINDS = KIND_HEAT
};

typedef struct
{
	guint32 kind;
	guint32 who;           /* a creature or a thing, 0 for neither */
	guint32 how;           /* LrgLifeSense */
	guint32 fresh;         /* the senses of this very look */
	gdouble at[3];
	gdouble certainty;
	gdouble fear;
	gdouble age;
} LifePercept;

/* What it has learned to fear, over what its kind does. */
typedef struct
{
	guint32 kind;
	gdouble fear;
} Dread;

/* What was somewhere. */
typedef struct
{
	guint32  kind;
	guint32  who;
	guint32  place;
	gboolean told;         /* by somebody else, not seen */
	gdouble  at[3];
	gdouble  strength;     /* 0 to 1 */
	gdouble  age;          /* h */
} LifeMemory;

/* What it thinks of somebody. */
typedef struct
{
	guint32 who;
	gdouble opinion;       /* -1 to 1 */
} LifeTie;

typedef struct
{
	guint32       id;
	guint32       species;     /* place in the list of species */
	gchar        *name;
	gboolean      guided;      /* somebody else moves it */
	gboolean      alive;
	gdouble       at[3];
	gdouble       velocity[3];
	gdouble       heading[3];
	gdouble       home[3];
	LrgWarmth     warmth;
	LrgConditions there;
	gdouble       water;
	gdouble       unfed;       /* h */
	gdouble       undrunk;     /* h */
	gdouble       sleepless;   /* h of sleep that it lacks */
	gdouble       health;
	gdouble       breath;
	gboolean      winded;
	gdouble       needs[LRG_LIFE_N_NEEDS];
	guint32       need;
	guint32       action;
	gboolean      busy;
	gdouble       doing;       /* s that it does that */
	gdouble       goal[3];
	gdouble       pace;
	guint32       target;
	guint32       place;
	guint32       routine;     /* its place in the list of routines from 1 on, 0 for none */
	gboolean      due;         /* has something to do at this hour; found anew at each thought */
	gboolean      begins;      /* and had not at the thought before: of this thought only */
	gboolean      on_duty;     /* does what its routine says, not what it needs */
	guint32       task;        /* the kind that is the word for that */
	guint32       shut[LIFE_SHUT];        /* places it could not get to */
	gdouble       shut_for[LIFE_SHUT];    /* h that it leaves them alone */
	guint32       herd;        /* whom it follows; its own number when it leads */
	gdouble       aside[2];    /* x and z: out of the way of its like, at most 1 long */
	gboolean      sent;
	gdouble       sent_to[3];
	gdouble       sent_pace;
	gdouble       held;        /* s that it waits at a door */
	gdouble       waited;      /* s since it thought last */
	gdouble       lived;       /* s of the game since then */
	guint32       thoughts;
	gdouble       walked;      /* m since its last mark on the ground */
	gdouble       bit;         /* s since it bit */
	guint32       n_percepts;
	LifePercept   percepts[LIFE_PERCEPTS];
	guint32       n_dreads;
	Dread         dreads[LIFE_DREADS];
	guint32       n_memories;
	LifeMemory    memories[LIFE_MEMORIES];
	guint32       n_ties;
	LifeTie       ties[LIFE_TIES];
	gint64        left;        /* the clock when it went away */
	/* of a guest; not in a state */
	gboolean      untold;      /* away because the server has not told of it */
	gdouble       told_at[3];  /* where it is by what the server said */
	gdouble       told_for;    /* s since then */
} Creature;

typedef struct
{
	guint32 id;
	guint32 kind;
	guint32 owner;             /* kind of its owner's name, 0 for none */
	guint32 name;              /* the same of its own */
	guint32 seats;
	gdouble at[3];
	gdouble radius;
	gdouble amount;
	gdouble most;
	gdouble grows;
	gboolean carcass;
} Place;

typedef struct
{
	guint32 id;
	guint32 kind;
	gdouble at[3];
	gdouble size;
	gdouble loudness;
	gdouble scent;
} Thing;

/* A noise or a sight of one moment. */
typedef struct
{
	guint32 kind;
	guint32 who;
	gdouble at[3];
	gdouble loudness;          /* below the hearing of all when it is to be seen */
	gdouble size;
} Moment;

typedef enum
{
	NEWS_ACTION,
	NEWS_DIED,
	NEWS_BIT,
	NEWS_CALLED,
	NEWS_TOLD
} NewsKind;

/* What is to be told at the end of the step. */
typedef struct
{
	NewsKind kind;
	guint32  id;
	guint32  other;
	gdouble  number;
	guint32  what;
} News;

/* What a species has to do with a kind, worked out once. */
typedef struct
{
	gfloat   fear;
	gboolean eats;
} Bond;

typedef struct
{
	LrgSpecies *species;
	guint32     kind;
	GArray     *bonds;         /* Bond by kind */
	guint       revision;
} Kind;

struct _LrgLife
{
	GObject         parent_instance;

	LrgOutdoors    *outdoors;
	LrgScentField  *scent;
	guint32         seed;

	GPtrArray      *kinds;     /* texts; the number of the first is 1 */
	GHashTable     *kind_ids;
	GArray         *species;   /* Kind */
	GPtrArray      *routines;
	GPtrArray      *creatures;
	GPtrArray      *away;      /* those that are somewhere else, also by their numbers */
	GHashTable     *by_id;     /* id to Creature */
	GArray         *places;
	GArray         *things;
	GArray         *moments;
	GArray         *news;
	guint           loads;           /* how many states it took */
	gboolean        told;            /* a guest: LrgLifeReplica says what they do */
	guint32         next_id;
	guint64         steps;
	gdouble         scent_waited;
	gdouble         scent_aged;
	GArray         *eyes;      /* gdouble */

	LrgLookFunc     look;
	gpointer        look_data;
	GDestroyNotify  look_destroy;
	LrgLifeLightFunc light;    /* what lamps do, or NULL */
	gpointer        light_data;
	GDestroyNotify  light_destroy;
};

#define LIFE_CREATURE(self, i) ((Creature *) g_ptr_array_index ((self)->creatures, (i)))
#define LIFE_AWAY(self, i)     ((Creature *) g_ptr_array_index ((self)->away, (i)))
#define LIFE_PLACE(self, i)    (&g_array_index ((self)->places, Place, (i)))
#define LIFE_THING(self, i)    (&g_array_index ((self)->things, Thing, (i)))
#define LIFE_NUMBERS(self, c)  (_lrg_species_get_numbers (g_array_index ((self)->species, Kind, (c)->species).species))

G_GNUC_INTERNAL
Creature * _lrg_life_find_creature (LrgLife *self,
                                    guint    id);
G_GNUC_INTERNAL
Place * _lrg_life_find_place (LrgLife *self,
                              guint    id);
G_GNUC_INTERNAL
const Bond * _lrg_life_get_bond (LrgLife *self,
                                 guint    species,
                                 guint    kind);
/* the ground is there under one that goes by itself */
G_GNUC_INTERNAL
void _lrg_life_set_level (LrgLife *self,
                          guint    id,
                          gdouble  y);
/* Where it looks, 1 long */
void _lrg_life_set_heading (LrgLife       *self,
                            guint          id,
                            const gdouble *heading);
/* somebody guides it now, or nobody */
G_GNUC_INTERNAL
void _lrg_life_set_guided (LrgLife  *self,
                           guint     id,
                           gboolean  guided);
/* how many are at a place and about it */
G_GNUC_INTERNAL
guint _lrg_life_count_busy (LrgLife *self,
                            guint    place);
/* it waits: for a door to open, or because it does not */
G_GNUC_INTERNAL
void _lrg_life_hold (LrgLife  *self,
                     guint     id,
                     gdouble   seconds,
                     gboolean  locked);
/* how much this one fears one of a kind, 0 to 1; @who may be 0 */
G_GNUC_INTERNAL
gdouble _lrg_life_get_dread (LrgLife        *self,
                             const Creature *c,
                             guint           kind,
                             guint           who);
/* 0 to below 1, the same for the same four */
G_GNUC_INTERNAL
gdouble _lrg_life_chance (LrgLife *self,
                          guint    a,
                          guint64  b,
                          guint    c);
/* what is in the way between two places */
G_GNUC_INTERNAL
gboolean _lrg_life_is_between (LrgLife       *self,
                               const gdouble *a,
                               const gdouble *b);
G_GNUC_INTERNAL
void _lrg_life_tell (LrgLife  *self,
                     NewsKind  kind,
                     guint     id,
                     guint     other,
                     gdouble   number,
                     guint     what);
G_GNUC_INTERNAL
void _lrg_life_lose_health (LrgLife       *self,
                            Creature      *c,
                            gdouble        share,
                            guint          kind,
                            guint          who,
                            const gdouble *from);

/* the rain where nothing keeps it off, m/s */
G_GNUC_INTERNAL
gdouble _lrg_outdoors_find_open_rain (LrgOutdoors   *self,
                                      const gdouble *point);

/* how much of its year is over at a time, and how many days that year has */
G_GNUC_INTERNAL
gdouble _lrg_world_clock_find_year_share (LrgWorldClock *self,
                                          gint64         ticks,
                                          guint         *out_days);

/* --- LrgLifeReplica --- */

/* s that a guest has one go on as it was told */
#define LIFE_UNTOLD 2.0

/* What a server says of one */
typedef struct
{
	gdouble  at[3];
	gdouble  velocity[3];
	gdouble  heading[3];
	gdouble  health;
	guint    action;
	gboolean busy;
	gboolean alive;
} LifeTold;

/* While it is told nobody in it does anything by himself; all are away to begin with */
G_GNUC_INTERNAL
void _lrg_life_set_told (LrgLife  *self,
                         gboolean  told);
G_GNUC_INTERNAL
gboolean _lrg_life_is_told (LrgLife *self);
/* Sends one away that is out of sight, dead or alive; not one that somebody here guides */
G_GNUC_INTERNAL
void _lrg_life_hide (LrgLife *self,
                     guint    id);
G_GNUC_INTERNAL
void _lrg_life_show (LrgLife *self,
                     guint    id);
G_GNUC_INTERNAL
const gchar * _lrg_life_get_species_of (LrgLife *self,
                                        guint    id);
/* @fresh: it is put there, and does not have to go */
G_GNUC_INTERNAL
void _lrg_life_be_told (LrgLife        *self,
                        guint           id,
                        const LifeTold *is,
                        gboolean        fresh);

/* lrg-life-replicator.c: for one that comes into a told life.  The first takes away the
 * stand-in that has its @name; the second puts those there again that the server has told of
 * and that are not there, or only the one of that @name.  Nothing without an LrgLifeReplica. */
G_GNUC_INTERNAL
void _lrg_life_replica_make_room (LrgLife     *life,
                                  const gchar *name);
G_GNUC_INTERNAL
void _lrg_life_replica_put_back (LrgLife     *life,
                                 const gchar *name);

/* lrg-life-senses.c */
G_GNUC_INTERNAL
void _lrg_life_notice (LrgLife  *self,
                       Creature *c,
                       gdouble   dt);
G_GNUC_INTERNAL
void _lrg_life_notice_moment (LrgLife      *self,
                              Creature     *c,
                              const Moment *moment);
G_GNUC_INTERNAL
void _lrg_life_perceive (LrgLife       *self,
                         Creature      *c,
                         guint          kind,
                         guint          who,
                         LrgLifeSense   how,
                         const gdouble *at,
                         gdouble        certainty);
/* one of its own is afraid of something: now it is too */
G_GNUC_INTERNAL
void _lrg_life_take_fright (LrgLife        *self,
                            Creature       *c,
                            const Creature *other);
/* fear of all it has noticed, 0 to 1 */
G_GNUC_INTERNAL
gdouble _lrg_life_get_fear (Creature *c);

/* lrg-life-memory.c */
G_GNUC_INTERNAL
void _lrg_life_fade (LrgLife  *self,
                     Creature *c,
                     gdouble   hours);
G_GNUC_INTERNAL
void _lrg_life_recall (LrgLife  *self,
                       Creature *c,
                       gdouble   hours);
G_GNUC_INTERNAL
void _lrg_life_remember (LrgLife       *self,
                         Creature      *c,
                         guint          kind,
                         guint          who,
                         guint          place,
                         const gdouble *at,
                         gdouble        strength);
G_GNUC_INTERNAL
gboolean _lrg_life_knows_place (const Creature *c,
                                guint           place);
/* how uneasy it is about going there, for what it remembers, 0 to 1 */
G_GNUC_INTERNAL
gdouble _lrg_life_get_misgiving (LrgLife        *self,
                                 const Creature *c,
                                 const gdouble  *at);
G_GNUC_INTERNAL
gdouble _lrg_life_get_opinion (const Creature *c,
                               guint           who);
G_GNUC_INTERNAL
void _lrg_life_change_opinion (LrgLife  *self,
                               Creature *c,
                               guint     who,
                               gdouble   by);
/* @fear of its kind made that of @who */
G_GNUC_INTERNAL
gdouble _lrg_life_mix_fear (LrgLife        *self,
                            const Creature *c,
                            guint           who,
                            gdouble         fear);
G_GNUC_INTERNAL
void _lrg_life_forget_who (Creature *c,
                           guint     who);
G_GNUC_INTERNAL
void _lrg_life_forget_place (Creature *c,
                             guint     place);

#define ACTS      0.2      /* a need below that is none */

/* lrg-life-mind.c */
G_GNUC_INTERNAL
void _lrg_life_live (LrgLife  *self,
                     Creature *c,
                     gdouble   dt,
                     gdouble   aged);
G_GNUC_INTERNAL
void _lrg_life_decide (LrgLife  *self,
                       Creature *c,
                       gdouble   dt,
                       gdouble   aged);
G_GNUC_INTERNAL
void _lrg_life_go (LrgLife  *self,
                   Creature *c,
                   gdouble   dt);

static inline gdouble
life_far (const gdouble *a,
          const gdouble *b)
{
	const gdouble x = a[0] - b[0];
	const gdouble y = a[1] - b[1];
	const gdouble z = a[2] - b[2];

	return sqrt (x * x + y * y + z * z);
}

G_END_DECLS
