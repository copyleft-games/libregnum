/* lrg-air-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSound.  Three threads and the game:
 *
 *  - The game says where things are (a lock it shares with the next two).
 *  - The planner finds the ways of every sound to the listener, again and
 *    again, and makes the responses that have changed.
 *  - The solver runs the waves where nothing is known yet.
 *  - The audio thread renders.  It gets everything through a ring of messages
 *    and gives back what it no longer needs through another: it never locks,
 *    allocates or frees.
 *
 * What a sound is made of: arrivals, which are taps on a delay line of its own
 * (the first arrival, what comes straight through walls, echoes of flat
 * walls), each with its delay, four shelves for the octaves and a place around
 * the head; and a send, late by the same way, into one of a few convolvers
 * with the response of the rooms.  What jumps is faded over.
 *
 * What moves has the right pitch only when its delay changes as evenly as it
 * moves.  Places come once a frame and blocks are rendered several at a time,
 * whenever the device wants more, so a delay that simply follows the last place
 * goes in steps, and a tone warbles.  Therefore every plan says of what moment
 * it is, the audio thread knows which of its samples belongs to that moment,
 * and a delay goes in a straight line to where it has to be some frames later:
 * a little late, but exactly as fast as the thing itself.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-convolver-private.h"
#include "lrg-air-grid-private.h"
#include "lrg-air-responses-private.h"
#include "lrg-air-sound-private.h"
#include "lrg-air-immersion-private.h"
#include "lrg-air-wave-private.h"
#include "../audio/lrg-binaural.h"

#if defined (__SSE__)
#include <xmmintrin.h>
#endif

#define SPEED        343.2f
#define HEAD         0.0875f      /* m, radius */
#define N_TAPS       8u           /* arrivals of a sound */
#define N_LANES      (2u * N_TAPS)
#define N_SHELVES    4u
#define N_STAGES     (N_SHELVES + 1u)      /* and the head */
#define N_SENDS      2u
#define N_FIRST      2u           /* arrivals that can have a filter of their own: the way, and through the wall */
#define MOST_OWN     64u          /* of those filters */
#define MAX_SOUNDS   256u
#define MAX_SLOTS    32u
#define RING         1024u        /* messages */
#define TAPS         8            /* samples an interpolated one is made of */
#define PHASES       256
#define FADE_BLOCKS  8u           /* of a response into the next: 43 ms */
#define JUMP         0.004f       /* s: a delay that changes more than by moving jumps */
#define FASTEST      400.0f       /* m/s: what is faster was put somewhere else */
#define MOST_BEHIND  0.15f        /* s that what moves is heard late, for want of frames */
#define CLOCK        0.3          /* s, time constant for finding out how the clocks lie */
#define GLIDE        0.030f       /* s, time constant of everything that glides */
#define REST         0.25         /* s a door has to be still before waves run */
#define REACH_OF_WAYS 230.0f      /* m: as late as a sound can be */
#define MARGIN       0.03         /* s a pulse of a live level is late, so that none is too late */
#define DRIFT        0.05         /* s the clocks may be apart before they are set anew */
#define WARMING      1.0f         /* s, time constant of the speed of sound */
#define CROSSINGS    32           /* of the sinc that turns one rate into another, to each side */
#define FINENESS     256          /* values between two of them */
#define HISTORY      4096u        /* frames: 24 times as fast is the most */

#define LOUDEST      1e7f         /* Pa: a hundred atmospheres are no sound */
#define FURTHEST     1e7f         /* m */

/* Whether something can be there.  One place that is no number would go into
 * every filter it meets, and stay. */
static gboolean
is_place (const gfloat *p)
{
	return fabsf (p[0]) < FURTHEST && fabsf (p[1]) < FURTHEST && fabsf (p[2]) < FURTHEST;
}

/* ==========================================================================
 * Messages
 * ========================================================================== */

typedef struct
{
	gfloat delay;                 /* samples */
	gfloat base;                  /* gain at the lowest octaves */
	gfloat shelf[N_SHELVES];      /* what each shelf multiplies above it */
	gfloat late[2];               /* samples more to each ear */
	gfloat shade[2];              /* of high notes at each ear */
	gfloat pan[2];
	gboolean around;              /* for ears that were measured: none of the last three, but */
	gfloat toward[3];             /* where it comes from, in the world */
} TapPlan;

typedef enum
{
	MESSAGE_START,
	MESSAGE_PLAN,
	MESSAGE_STOP,
	MESSAGE_RESPONSE,
	MESSAGE_SLOT,
	MESSAGE_HUSH        /* nothing that came before it is heard any more */
} MessageKind;

typedef struct
{
	MessageKind     kind;
	guint           at;           /* sound or slot */
	guint           id;
	/* start */
	gfloat         *samples;
	gsize           n;
	gboolean        loop;
	LrgAudioSource *source;
	gfloat          scale;
	gboolean        timed;        /* its first sample is @begins of what is handed out; it wraps */
	guint           begins;
	/* plan */
	guint           jumps;        /* bits of taps that are another arrival now */
	TapPlan         taps[N_TAPS];
	gboolean        offline;      /* the moment is counted in samples */
	gint64          when;         /* the moment the plan is of, us */
	guint           when_frames;  /* or in samples handed out; it wraps */
	gint            slot;         /* -1 for none */
	gboolean        send_jumps;
	gfloat          send_delay;
	gfloat          send_gain;
	/* response, slot */
	AirFilter      *filter;
	TapPlan         first;        /* where it comes from */
} Message;

typedef enum
{
	GONE_SAMPLES,
	GONE_FILTER,
	GONE_SOUND
} GoneKind;

typedef struct
{
	GoneKind  kind;
	guint     at;
	guint     id;
	gpointer  what;
	gpointer  source;
} Gone;

/* ==========================================================================
 * The audio thread's side
 * ========================================================================== */

typedef struct
{
	gfloat gain;
	gfloat goal;
	gfloat delay;
	gfloat delay_goal;
	gfloat slope;                 /* samples a block while Voice.ramp lasts */
	gboolean jumping;
	gint   slot;
} Send;

typedef struct
{
	gboolean        used;
	gboolean        planned;      /* a plan has come */
	gboolean        over;         /* no more samples */
	guint           id;
	gfloat         *samples;
	gsize           n;
	gsize           at;
	gboolean        loop;
	LrgAudioSource *source;
	gfloat          scale;
	gfloat          fade;         /* of the sound itself, for stopping */
	gboolean        stopping;
	gboolean        timed;
	guint           begins;
	guint           wait;         /* samples until its first */
	guint           silent;       /* samples since its last */

	gfloat         *line;
	guint           written;      /* wraps with the line */

	/* taps: what is, and what it glides to */
	TapPlan         now[N_TAPS];
	TapPlan         goal[N_TAPS];
	gfloat          ramp;                 /* blocks until delays are where they have to be */
	gfloat          slope[N_TAPS];        /* what they change by in one */
	gfloat          late_slope[N_TAPS][2];
	gfloat          open[N_TAPS];         /* 0 .. 1 while it fades out and in for a jump */
	guint8          jumping[N_TAPS];
	gfloat          low[N_STAGES][N_LANES] __attribute__ ((aligned (32)));
	Send            sends[N_SENDS];
	/* for ears that were measured */
	gfloat          way[N_TAPS][3];       /* where each comes from now, on the way to its goal */
	gfloat          loud[N_FIRST];        /* mean square of late */
	guint           own[N_FIRST];         /* the filter it has, from 1 on */
	gboolean        begun;                /* something of it has been heard */
} Voice;

/* A filter of its own for one arrival. */
typedef struct
{
	gboolean taken;
	guint    voice;
	guint    tap;
	gfloat   share;               /* the rest goes into the field that all share */
	gboolean leaves;
} Own;

typedef struct
{
	AirConvolver *convolver;
	AirFilter    *waiting;        /* the next response, while one is faded in */
	gboolean      has_waiting;
	gfloat        input[AIR_BLOCK];
	gboolean      fed;
	gfloat        early[2u * AIR_BLOCK];   /* the last block and this one */
	TapPlan       now;
	TapPlan       goal;
	gfloat        shade_low[2];
	gfloat        shut;           /* 0 .. 1 while it goes over to ears of another kind */
	gfloat        way[3];
	gboolean      placed;         /* @way is something */
	gboolean      loud;
} Slot;

/* ==========================================================================
 * The planner's side
 * ========================================================================== */

typedef enum
{
	SOUND_FREE,
	SOUND_NEW,          /* asked for, not on the audio thread */
	SOUND_PLAYING,
	SOUND_ENDING        /* asked to stop */
} SoundState;

typedef struct
{
	SoundState      state;
	guint           id;
	gfloat          at[3];
	gfloat          seen[3];      /* where it was at the last update */
	gfloat          forward[3];
	gfloat          gain;
	gfloat          peak;         /* pascal */
	gboolean        directed;
	gfloat          directivity[LRG_AIR_N_BANDS][LRG_AIR_N_ANGLES];
	/* until it is on the audio thread */
	gfloat         *samples;
	gsize           n;
	gboolean        loop;
	LrgAudioSource *source;
	gfloat          scale;
	gboolean        timed;
	guint           begins;
	/* the planner's own */
	gboolean        started;
	gboolean        stop_sent;
	gfloat          was[3];               /* where it was, when, and how it moves */
	gint64          when;
	gfloat          velocity[3];
	gfloat          moved;                /* metres since the last round */
	gfloat          speed;                /* of sound on the way to the listener; 0: not known */
	gfloat          send_delay;           /* s; below 0 before the first */
	gfloat          lengths[N_TAPS];      /* of the arrivals in the taps, 0 for a free one */
	gfloat          ways[N_TAPS][3];
	gint            slot;
	gfloat          quality;
	gfloat          top;
} Sound;

/* What plays in a convolver. */
typedef struct
{
	gfloat   source[3];           /* that the response was made for */
	gfloat   listener[3];
	gfloat   wanted[3];           /* the source it should be for */
	guint    room;                /* that is in */
	gboolean ready;               /* has a response */
	guint    users;
	gfloat   loudness;
	guint64  serial;              /* the number of the snapshot */
	guint64  stamp;
	gint64   made;
	gfloat   quality;
	gfloat   top;
	gfloat   lead;
	gfloat   arrival;             /* of the first arrival, that is not in the response */
	guint    rate;                /* it was made at, for the speed of sound there */
	gboolean point;               /* made for a microphone, the same for both ears */
} Zone;

struct _LrgAirSound
{
	GObject          parent_instance;

	guint            rate;
	guint            max_sounds;
	guint            line_size;       /* a power of two */

	/* the game's: under the lock */
	GMutex           lock;
	GCond            wake;            /* the planner */
	GCond            wake_solver;
	Sound           *sounds;
	guint            next_id;
	LrgAirGrid      *grid;
	LrgAirSnapshot  *snapshot;
	gboolean         new_grid;        /* it is of another one than the last */
	LrgAirResponses *responses;
	LrgAirState     *air;             /* how warm it is, and the wind; NULL: 20 degrees, calm */
	gboolean         following;
	gdouble          offset_of_level; /* s from the clock of the level to the samples handed out */
	gfloat           listener[3];
	gfloat           forward[3];
	gfloat           up[3];
	gboolean         has_listener;
	LrgAirEars       ears;
	guint            want_slots;      /* asked for: the planner takes it over */
	guint            max_slots;       /* the planner's */
	LrgHrtf         *head;            /* asked for; NULL for the one there always is */
	gchar           *head_name;       /* or by its name, or its file: the planner reads it */
	gboolean         new_head;
	gboolean         headless;        /* there was none to be had; the planner's */
	gfloat           live_cell;
	gfloat           live_seconds;
	gfloat           live_reach;
	LrgGpuCompute   *compute;
	guint            solves_for;      /* counts what the waves are for: other cells, another store */
	gboolean         offline;
	gboolean         quit;
	gboolean         off;             /* takes no sounds */
	gboolean         hush;            /* the audio thread is to drop what it has, before anything new */
	guint            news;            /* updates the planner has not seen */
	gint64           when;            /* the moment of the last, us: of the clock, or offline of the samples */
	guint            when_frames;
	gfloat           heard_at[3];     /* the listener then */
	gfloat           faces[3];
	gfloat           above[3];
	gboolean         heard;           /* there was one */
	gint64           changed;         /* when the snapshot last did */
	gboolean         had_gpu;         /* waves have run on the graphics card; the caller's */
	AirWavePrograms *programs;        /* the caller's too, for the graphics card of @programs_of */
	LrgGpuCompute   *programs_of;     /* not a reference */

	GMutex           planning;        /* one planner at a time */
	GThread         *planner;
	GThread         *solver;

	/* the planner's, under planning */
	LrgAirPaths     *paths;
	LrgAirResponses *store;           /* the responses of this round */
	gfloat           paths_air[3];    /* kelvin, humidity, pascal they work with */
	LrgAirState     *plan_air;        /* of this round */
	Zone             zones[MAX_SLOTS];
	gfloat           stood[3];        /* the listener in the last round, and when that was */
	gint64           stood_when;

	/* the solver's */
	GMutex           solving;
	AirRun          *run;
	gboolean         run_begun;       /* its fields are worked out */
	gboolean         run_started;     /* and are on what they run on */
	gboolean         run_on_gpu;      /* then only lrg_air_sound_update() may drop it */
	guint            run_for;
	guint            settled_for;
	gfloat           settled[3];      /* where places were made around */
	guint64          settled_serial;
	gboolean         has_settled;
	GArray          *hopeless;        /* guint: places waves cannot start from, times levels */

	/* messages: written under planning, read by the audio thread */
	Message         *ring;
	gint             ring_in;
	gint             ring_out;
	Gone            *gone;
	gint             gone_in;
	gint             gone_out;

	/* the audio thread's */
	Voice           *voices;
	Slot            *slots;           /* MAX_SLOTS */
	gfloat           block[2u * AIR_BLOCK];
	guint            block_left;      /* frames of it not handed out yet */
	gint             cut;             /* those are not to be heard */
	gfloat         (*sinc)[TAPS];     /* PHASES + 1 */

	LrgBinaural     *binaural;        /* made by the planner when it is first needed, then for good */
	Own              owns[MOST_OWN];
	gint             max_own;

	AirImmersion     immersion;       /* before the ear */

	/* for a mixer at another rate */
	gfloat           history[2u * HISTORY];   /* a ring, of frames of @history_channels */
	guint64          history_n;       /* frames that went into it */
	guint64          history_at;      /* where the next sample is: frames */
	guint            history_part;    /* and parts of one, of @history_rate */
	guint            history_rate;
	guint            history_channels;

	LrgAirEarFunc    ear;
	gpointer         ear_data;
	GDestroyNotify   ear_destroy;
	gfloat           full_scale;      /* pascal */

	gint             handed;          /* samples handed out; it wraps */
	/* the audio thread's own again: which sample is played when */
	gint64           made;            /* samples rendered */
	gdouble          offset[2];       /* of them against the clock, smoothed once and twice */
	guint            n_offset;
	gint64           plan_when;       /* the last moment a plan was of */
	gfloat           behind;          /* samples that what moves is late */
	gint             ends;            /* every sound is to stop */

	/* microseconds, in tenths, for the game to read */
	gint             load_sum;
	gint             load_n;
	gint             load_worst;
};

enum
{
	PROP_0,
	PROP_RATE,
	PROP_MAX_SOURCES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_air_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAirSound, lrg_air_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_air_sound_source_init))

GType
lrg_air_ears_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_EARS_HEADPHONES, "LRG_AIR_EARS_HEADPHONES", "headphones" },
			{ LRG_AIR_EARS_SPEAKERS, "LRG_AIR_EARS_SPEAKERS", "speakers" },
			{ LRG_AIR_EARS_POINT, "LRG_AIR_EARS_POINT", "point" },
			{ LRG_AIR_EARS_BINAURAL, "LRG_AIR_EARS_BINAURAL", "binaural" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirEars", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * Rings: one writer, one reader
 * ========================================================================== */

static gboolean
send_message (LrgAirSound   *self,
              const Message *message)
{
	const gint in = self->ring_in;

	if (in - g_atomic_int_get (&self->ring_out) >= (gint) RING)
		return FALSE;
	self->ring[(guint) in % RING] = *message;
	g_atomic_int_set (&self->ring_in, in + 1);
	return TRUE;
}

/* On the audio thread: gives something back.  The ring holds more than there
 * can be on the way. */
static gboolean
give_back (LrgAirSound *self,
           GoneKind     kind,
           guint        at,
           guint        id,
           gpointer     what,
           gpointer     source)
{
	const gint in = self->gone_in;
	Gone      *gone = &self->gone[(guint) in % RING];

	if (in - g_atomic_int_get (&self->gone_out) >= (gint) RING)
		return FALSE;
	gone->kind = kind;
	gone->at = at;
	gone->id = id;
	gone->what = what;
	gone->source = source;
	g_atomic_int_set (&self->gone_in, in + 1);
	return TRUE;
}

/* ==========================================================================
 * Rendering
 * ========================================================================== */

static void
begin_voice (LrgAirSound   *self,
             const Message *message)
{
	Voice *voice = &self->voices[message->at];
	gfloat *line = voice->line;

	memset (voice, 0, sizeof *voice);
	voice->line = line;
	memset (line, 0, self->line_size * sizeof (gfloat));
	voice->used = TRUE;
	voice->id = message->id;
	voice->samples = message->samples;
	voice->n = message->n;
	voice->loop = message->loop;
	voice->source = message->source;
	voice->scale = message->scale;
	voice->timed = message->timed;
	voice->begins = message->begins;
	voice->fade = 1.0f;
	voice->sends[0].slot = -1;
	voice->sends[1].slot = -1;
}

/* How many samples ago the moment of a plan was, seen from the block that is to
 * be rendered, and how far behind what moves has to be so that the next plan
 * comes before this one is done. */
static gfloat
age_of_plan (LrgAirSound   *self,
             const Message *message)
{
	gdouble age;
	gfloat  every;
	gfloat  needs;

	if (message->offline)
		age = (gint) ((guint) self->made - message->when_frames);
	else
		age = (gdouble) self->made - ((gdouble) message->when * 1e-6 * self->rate + self->offset[1]);
	every = (gfloat) (message->when - self->plan_when) * 1e-6f * (gfloat) self->rate;
	if (every != 0.0f)
	{
		self->plan_when = message->when;
		/* a break is no slow frame */
		if (every > 0.0f && every < 0.25f * (gfloat) self->rate)
		{
			needs = MIN (every + MAX ((gfloat) age, 0.0f) + 1.5f * AIR_BLOCK, MOST_BEHIND * (gfloat) self->rate);
			/* gently: this is heard as pitch too */
			self->behind += CLAMP (needs - self->behind, -0.002f * every, 0.08f * every);
		}
	}
	return (gfloat) CLAMP (age, -0.5 * self->rate, 0.5 * self->rate);
}

static void
take_plan (LrgAirSound   *self,
           Voice         *voice,
           const Message *message)
{
	const gboolean first = !voice->planned;
	const gfloat   age = age_of_plan (self, message);
	const gfloat   ramp = MAX ((self->behind - age) / (gfloat) AIR_BLOCK, 1.0f);
	guint          t;
	guint          s;
	gint           mine = -1;

	for (t = 0; t < N_TAPS; t++)
	{
		voice->goal[t] = message->taps[t];
		if (!first && message->taps[t].base <= 0.0f)
		{
			/* one that ends does so where it is */
			voice->goal[t] = voice->now[t];
			voice->goal[t].base = 0.0f;
			voice->jumping[t] = 0;
		}
		else if (first)
		{
			voice->now[t] = message->taps[t];
			voice->open[t] = 1.0f;
			memcpy (voice->way[t], message->taps[t].toward, sizeof voice->way[t]);
		}
		else if ((message->jumps >> t & 1u) || message->taps[t].around != voice->now[t].around)
			voice->jumping[t] = 1;
		voice->slope[t] = (voice->goal[t].delay - voice->now[t].delay) / ramp;
		for (s = 0; s < 2; s++)
			voice->late_slope[t][s] = (voice->goal[t].late[s] - voice->now[t].late[s]) / ramp;
	}
	voice->ramp = ramp;
	voice->planned = TRUE;
	for (s = 0; s < N_SENDS; s++)
	{
		if (voice->sends[s].slot == message->slot && message->slot >= 0)
			mine = (gint) s;
		else
		{
			voice->sends[s].goal = 0.0f;
			voice->sends[s].slope = 0.0f;
		}
	}
	if (message->slot < 0)
		return;
	if (mine < 0)
	{
		/* the quieter one makes room */
		mine = voice->sends[0].slot < 0 || (voice->sends[1].slot >= 0 && voice->sends[0].gain <= voice->sends[1].gain) ? 0 : 1;
		voice->sends[mine].slot = message->slot;
		voice->sends[mine].gain = first ? message->send_gain : 0.0f;
		voice->sends[mine].delay = message->send_delay;
		voice->sends[mine].jumping = FALSE;
	}
	else if (message->send_jumps || (voice->sends[mine].goal <= 0.0f
	                                 && fabsf (voice->sends[mine].delay - message->send_delay) > JUMP * (gfloat) self->rate))
		voice->sends[mine].jumping = TRUE;
	voice->sends[mine].goal = message->send_gain;
	voice->sends[mine].delay_goal = message->send_delay;
	voice->sends[mine].slope = (message->send_delay - voice->sends[mine].delay) / ramp;
}

/* The filters of a sound that ends are for others. */
static void
leave_filters (LrgAirSound *self,
               Voice       *voice)
{
	guint t;

	for (t = 0; t < N_FIRST; t++)
		if (voice->own[t] > 0)
		{
			self->owns[voice->own[t] - 1u].taken = FALSE;
			voice->own[t] = 0;
		}
}

/* Everything ends here and now, and nothing of it rings on. */
static void
hush (LrgAirSound *self)
{
	guint i;

	for (i = 0; i < self->max_sounds; i++)
	{
		Voice *voice = &self->voices[i];

		if (!voice->used)
			continue;
		leave_filters (self, voice);
		if (give_back (self, GONE_SOUND, i, voice->id, voice->samples, voice->source))
		{
			voice->used = FALSE;
			voice->samples = NULL;
			voice->source = NULL;
		}
		else
			/* no room: it goes as soon as there is some */
			voice->stopping = TRUE;
	}
	for (i = 0; i < MAX_SLOTS; i++)
	{
		Slot         *slot = &self->slots[i];
		AirConvolver *convolver = g_atomic_pointer_get (&slot->convolver);

		if (convolver == NULL || !slot->loud)
			continue;
		_lrg_air_convolver_clear (convolver);
		memset (slot->early, 0, sizeof slot->early);
		slot->loud = FALSE;
	}
	if (g_atomic_pointer_get (&self->binaural) != NULL)
		lrg_binaural_clear (self->binaural);
}

static void
read_messages (LrgAirSound *self)
{
	gint out = self->ring_out;

	while (out != g_atomic_int_get (&self->ring_in))
	{
		const Message *message = &self->ring[(guint) out % RING];
		Voice         *voice = &self->voices[message->at < self->max_sounds ? message->at : 0];
		Slot          *slot = &self->slots[message->at < MAX_SLOTS ? message->at : 0];

		switch (message->kind)
		{
		case MESSAGE_START:
			begin_voice (self, message);
			break;
		case MESSAGE_PLAN:
			if (voice->used && voice->id == message->id)
				take_plan (self, voice, message);
			break;
		case MESSAGE_STOP:
			if (voice->used && voice->id == message->id)
				voice->stopping = TRUE;
			break;
		case MESSAGE_RESPONSE:
			/* one that never came to sound goes straight back */
			if (slot->has_waiting && slot->waiting != NULL)
				(void) give_back (self, GONE_FILTER, 0, 0, slot->waiting, NULL);
			slot->waiting = message->filter;
			slot->has_waiting = TRUE;
			/* fall through */
		case MESSAGE_SLOT:
			slot->goal = message->first;
			break;
		case MESSAGE_HUSH:
			hush (self);
			break;
		default:
			break;
		}
		out++;
		g_atomic_int_set (&self->ring_out, out);
	}
}

/* The next block of a sound, into its line. */
static void
feed (LrgAirSound *self,
      Voice       *voice)
{
	gfloat *out = voice->line + voice->written;
	gfloat  peak = 0.0f;
	guint   i = 0;

	memset (out, 0, AIR_BLOCK * sizeof (gfloat));
	if (voice->timed)
	{
		/* the one block that knows where it is */
		voice->wait = (guint) MAX ((gint) (voice->begins - (guint) self->made), 0);
		voice->timed = FALSE;
	}
	if (voice->wait > 0)
	{
		i = MIN (voice->wait, AIR_BLOCK);
		voice->wait -= i;
	}
	if (!voice->over && voice->source != NULL)
		voice->over = !lrg_audio_source_render (voice->source, out, AIR_BLOCK, 1, self->rate);
	while (!voice->over && voice->samples != NULL && i < AIR_BLOCK)
	{
		const guint n = (guint) MIN ((gsize) (AIR_BLOCK - i), voice->n - voice->at);

		memcpy (out + i, voice->samples + voice->at, n * sizeof (gfloat));
		i += n;
		voice->at += n;
		if (voice->at >= voice->n)
		{
			voice->at = 0;
			voice->over = !voice->loop;
		}
	}
	if (voice->stopping)
	{
		const gfloat step = 1.0f / 512.0f;

		for (i = 0; i < AIR_BLOCK; i++)
		{
			voice->fade = MAX (voice->fade - step, 0.0f);
			out[i] *= voice->fade;
		}
		if (voice->fade <= 0.0f)
			voice->over = TRUE;
	}
	for (i = 0; i < AIR_BLOCK; i++)
	{
		out[i] *= voice->scale;
		/* a source or a recording can hold anything */
		if (!(fabsf (out[i]) < LOUDEST))
			out[i] = 0.0f;
		peak = MAX (peak, fabsf (out[i]));
	}
	/* a block again at the end, so that reading never wraps inside a sample */
	if (voice->written == 0)
		memcpy (voice->line + self->line_size, out, TAPS * sizeof (gfloat));
	voice->written = (voice->written + AIR_BLOCK) & (self->line_size - 1u);
	if (peak > 0.0f || !voice->over)
		voice->silent = 0;
	else
		voice->silent = MIN (voice->silent + AIR_BLOCK, self->line_size);
}

/* Whether the last of a sound has been heard on every way. */
static gboolean
is_heard (const LrgAirSound *self,
          const Voice       *voice)
{
	gfloat longest = 0.0f;
	guint  t;
	guint  s;

	if (!voice->over || voice->silent == 0)
		return FALSE;
	for (t = 0; t < N_TAPS; t++)
		if (voice->now[t].base > 0.0f || voice->goal[t].base > 0.0f)
			for (s = 0; s < 2; s++)
				longest = MAX (longest, MAX (voice->now[t].delay + voice->now[t].late[s], voice->goal[t].delay + voice->goal[t].late[s]));
	for (s = 0; s < N_SENDS; s++)
		if (voice->sends[s].slot >= 0)
			longest = MAX (longest, MAX (voice->sends[s].delay, voice->sends[s].delay_goal));
	/* and the filters after it */
	return voice->silent >= MIN ((guint) longest + 1024u, self->line_size);
}

/* A block of the line with a delay that goes from @from to @to samples. */
static AIR_HOT void
read_line (const LrgAirSound *self,
           const Voice       *voice,
           gfloat             from,
           gfloat             to,
           gfloat            *out,
           guint              stride)
{
	/* the first sample of this block is this far behind what is written */
	const gdouble start = (gdouble) self->line_size + voice->written - AIR_BLOCK;
	const gdouble most = (gdouble) self->line_size - 2.0 * AIR_BLOCK;
	/* both ends: from further away than the line is long to nearer, @to alone
	 * would lead out of it */
	const gdouble begins = CLAMP ((gdouble) from, (gdouble) TAPS, most);
	const gdouble ends = CLAMP ((gdouble) to, (gdouble) TAPS, most);
	const gdouble step = 1.0 - (ends - begins) / AIR_BLOCK;
	gdouble       at = start - begins;
	guint         i;

	for (i = 0; i < AIR_BLOCK; i++, at += step)
	{
		const guint   base = (guint) at;
		const gfloat  phase = (gfloat) (at - base) * PHASES;
		const guint   p = (guint) phase;
		const gfloat  t = phase - (gfloat) p;
		const gfloat *a = self->sinc[p];
		const gfloat *b = self->sinc[MIN (p + 1u, PHASES)];
		const gfloat *x = voice->line + ((base - (guint) (TAPS / 2 - 1)) & (self->line_size - 1u));
		gfloat        sum = 0.0f;
		guint         k;

		for (k = 0; k < TAPS; k++)
			sum += x[k] * (a[k] + t * (b[k] - a[k]));
		out[i * stride] = sum;
	}
}

/* Where the shelves are, and the head. */
static const gfloat shelf_at[N_STAGES] = { 177.0f, 707.0f, 2828.0f, 5657.0f, SPEED / HEAD / (gfloat) G_PI };

/* The share a one-pole low-pass goes on by in a sample.  The corner of a shelf
 * lies in the middle between where it begins and ends. */
static gfloat
pole_of (guint  stage,
         gfloat gain,
         guint  rate)
{
	const gfloat f = stage < N_SHELVES ? shelf_at[stage] * sqrtf (CLAMP (gain, 0.01f, 4.0f)) : shelf_at[stage];

	return 1.0f - expf (-2.0f * (gfloat) G_PI * MIN (f, 0.4f * (gfloat) rate) / (gfloat) rate);
}

static inline gfloat
glide (gfloat *value,
       gfloat  goal,
       gfloat  share)
{
	const gfloat before = *value;

	*value += (goal - before) * share;
	return before;
}

/* A block of the way to @goal; returns where it began. */
static inline gfloat
advance (gfloat *value,
         gfloat  goal,
         gfloat  slope,
         gfloat  ramp)
{
	const gfloat before = *value;

	*value = ramp > 1.0f ? before + slope : goal;
	return before;
}

/* Nothing in the lanes of an arrival, and its filters as they are. */
static void
leave_lanes (const Voice *voice,
             guint        t,
             guint        group,
             gfloat     (*x)[8],
             gfloat      *gain,
             gfloat      *gain_step,
             gfloat     (*high)[8],
             gfloat     (*high_step)[8],
             gfloat     (*pole)[8],
             gfloat     (*low)[8])
{
	guint lane;
	guint s;
	guint i;

	for (lane = 2u * (t - group); lane < 2u * (t - group) + 2u; lane++)
	{
		for (i = 0; i < AIR_BLOCK; i++)
			x[i][lane] = 0.0f;
		gain[lane] = gain_step[lane] = 0.0f;
		for (s = 0; s < N_STAGES; s++)
		{
			high[s][lane] = high_step[s][lane] = pole[s][lane] = 0.0f;
			low[s][lane] = voice->low[s][2u * group + lane];
		}
	}
}

/* The arrivals of a sound, added to the ears. */
static AIR_HOT void
render_taps (LrgAirSound *self,
             Voice       *voice,
             gfloat      *out)
{
	const gfloat share = 1.0f - expf (-(gfloat) AIR_BLOCK / ((gfloat) self->rate * GLIDE));
	guint        group;

	for (group = 0; group < N_TAPS; group += 4)
	{
		gfloat  x[AIR_BLOCK][8] __attribute__ ((aligned (32)));
		gfloat  gain[8] __attribute__ ((aligned (32)));
		gfloat  gain_step[8] __attribute__ ((aligned (32)));
		gfloat  high[N_STAGES][8] __attribute__ ((aligned (32)));
		gfloat  high_step[N_STAGES][8] __attribute__ ((aligned (32)));
		gfloat  pole[N_STAGES][8] __attribute__ ((aligned (32)));
		gfloat  low[N_STAGES][8] __attribute__ ((aligned (32)));
		gboolean any = FALSE;
		guint   i;
		guint   l;
		guint   s;
		guint   t;

		for (t = group; t < group + 4u; t++)
			any |= !voice->now[t].around && (voice->now[t].base > 1e-9f || voice->goal[t].base > 1e-9f);
		if (!any)
			continue;
		for (t = group; t < group + 4u; t++)
		{
			TapPlan      *now = &voice->now[t];
			const TapPlan *goal = &voice->goal[t];
			const gfloat  open0 = voice->open[t];
			gfloat        open1 = 1.0f;
			gfloat        delay0;
			gfloat        delay1;
			guint         ear;

			if (now->around)
			{
				/* render_around() has it */
				leave_lanes (voice, t, group, x, gain, gain_step, high, high_step, pole, low);
				continue;
			}
			if (voice->jumping[t] == 1)
			{
				/* out, over, in again */
				open1 = MAX (open0 - 0.5f, 0.0f);
				if (open0 <= 0.0f || now->base <= 1e-9f)
				{
					voice->jumping[t] = 0;
					*now = *goal;
					voice->slope[t] = voice->late_slope[t][0] = voice->late_slope[t][1] = 0.0f;
					open1 = 0.5f;
					voice->open[t] = 0.0f;
					if (now->around)
					{
						/* from the next block on it is render_around()'s */
						memcpy (voice->way[t], goal->toward, sizeof voice->way[t]);
						for (s = 0; s < N_STAGES; s++)
							voice->low[s][2u * t] = voice->low[s][2u * t + 1u] = 0.0f;
						leave_lanes (voice, t, group, x, gain, gain_step, high, high_step, pole, low);
						continue;
					}
				}
			}
			else
				open1 = MIN (open0 + 0.5f, 1.0f);
			if (voice->jumping[t] == 1)
			{
				delay0 = delay1 = now->delay;
			}
			else
			{
				delay0 = advance (&now->delay, goal->delay, voice->slope[t], voice->ramp);
				delay1 = now->delay;
			}
			for (ear = 0; ear < 2; ear++)
			{
				const guint  lane = 2u * (t - group) + ear;
				const gfloat late0 = voice->jumping[t] ? now->late[ear]
				                                            : advance (&now->late[ear], goal->late[ear], voice->late_slope[t][ear], voice->ramp);
				const gfloat pan0 = voice->jumping[t] ? now->pan[ear] : glide (&now->pan[ear], goal->pan[ear], share);
				const gfloat shade0 = voice->jumping[t] ? now->shade[ear] : glide (&now->shade[ear], goal->shade[ear], share);
				const gfloat from = delay0 + late0;
				const gfloat to = delay1 + now->late[ear];

				gain[lane] = now->base * pan0 * voice->open[t];
				gain_step[lane] = now->pan[ear];                 /* the rest of it below */
				high[N_SHELVES][lane] = shade0 - 1.0f;
				high_step[N_SHELVES][lane] = (now->shade[ear] - shade0) / (gfloat) AIR_BLOCK;
				if (now->base > 1e-9f || goal->base > 1e-9f)
					read_line (self, voice, from, to, &x[0][lane], 8);
				else
					for (i = 0; i < AIR_BLOCK; i++)
						x[i][lane] = 0.0f;
			}
			for (s = 0; s < N_SHELVES; s++)
			{
				const gfloat before = voice->jumping[t] ? now->shelf[s] : glide (&now->shelf[s], goal->shelf[s], share);

				for (ear = 0; ear < 2; ear++)
				{
					high[s][2u * (t - group) + ear] = before - 1.0f;
					high_step[s][2u * (t - group) + ear] = (now->shelf[s] - before) / (gfloat) AIR_BLOCK;
				}
			}
			if (!voice->jumping[t])
				(void) glide (&now->base, goal->base, share);
			if (goal->base <= 1e-9f && now->base < 1e-7f)
				now->base = 0.0f;
			for (ear = 0; ear < 2; ear++)
			{
				const guint lane = 2u * (t - group) + ear;

				gain_step[lane] = (now->base * gain_step[lane] * open1 - gain[lane]) / (gfloat) AIR_BLOCK;
				for (s = 0; s < N_STAGES; s++)
				{
					pole[s][lane] = pole_of (s, s < N_SHELVES ? now->shelf[s] : 1.0f, self->rate);
					low[s][lane] = voice->low[s][2u * group + lane];
				}
			}
			voice->open[t] = open1;
		}
		for (i = 0; i < AIR_BLOCK; i++)
		{
			gfloat *v = x[i];
			gfloat  left = 0.0f;
			gfloat  right = 0.0f;

			for (s = 0; s < N_STAGES; s++)
				for (l = 0; l < 8; l++)
				{
					low[s][l] += pole[s][l] * (v[l] - low[s][l]);
					v[l] += high[s][l] * (v[l] - low[s][l]);
					high[s][l] += high_step[s][l];
				}
			for (l = 0; l < 8; l++)
			{
				v[l] *= gain[l];
				gain[l] += gain_step[l];
			}
			for (l = 0; l < 8; l += 2)
			{
				left += v[l];
				right += v[l + 1u];
			}
			out[2u * i] += left;
			out[2u * i + 1u] += right;
		}
		for (s = 0; s < N_STAGES; s++)
			for (l = 0; l < 8; l++)
				voice->low[s][2u * group + l] = low[s][l];
	}
}

/* The octaves of eight arrivals, each in a lane. */
static AIR_HOT void
shape_lanes (gfloat (*x)[N_TAPS],
             gfloat (*high)[N_TAPS],
             gfloat (*high_step)[N_TAPS],
             gfloat (*pole)[N_TAPS],
             gfloat (*low)[N_TAPS],
             gfloat  *gain,
             gfloat  *gain_step)
{
	guint i;
	guint l;
	guint s;

	for (i = 0; i < AIR_BLOCK; i++)
	{
		gfloat *v = x[i];

		for (s = 0; s < N_SHELVES; s++)
			for (l = 0; l < N_TAPS; l++)
			{
				low[s][l] += pole[s][l] * (v[l] - low[s][l]);
				v[l] += high[s][l] * (v[l] - low[s][l]);
				high[s][l] += high_step[s][l];
			}
		for (l = 0; l < N_TAPS; l++)
		{
			v[l] *= gain[l];
			gain[l] += gain_step[l];
		}
	}
}

/* The arrivals of a sound for ears that were measured: each once, with where it
 * comes from.  The first can have a filter of their own; the others, and those
 * that are quieter, go into the field that all sounds share. */
static void
render_around (LrgAirSound *self,
               LrgBinaural *binaural,
               Voice       *voice)
{
	const gfloat share = 1.0f - expf (-(gfloat) AIR_BLOCK / ((gfloat) self->rate * GLIDE));
	gfloat       x[AIR_BLOCK][N_TAPS] __attribute__ ((aligned (32)));
	gfloat       gain[N_TAPS] __attribute__ ((aligned (32))) = { 0 };
	gfloat       gain_step[N_TAPS] __attribute__ ((aligned (32))) = { 0 };
	gfloat       high[N_SHELVES][N_TAPS] __attribute__ ((aligned (32))) = { { 0 } };
	gfloat       high_step[N_SHELVES][N_TAPS] __attribute__ ((aligned (32))) = { { 0 } };
	gfloat       pole[N_SHELVES][N_TAPS] __attribute__ ((aligned (32))) = { { 0 } };
	gfloat       low[N_SHELVES][N_TAPS] __attribute__ ((aligned (32))) = { { 0 } };
	gfloat       from[N_TAPS][3];
	guint        heard = 0;
	guint        i;
	guint        k;
	guint        s;
	guint        t;

	for (t = 0; t < N_TAPS; t++)
	{
		TapPlan       *now = &voice->now[t];
		const TapPlan *goal = &voice->goal[t];
		const gfloat   open0 = voice->open[t];
		gfloat         open1;
		gfloat         delay0;

		if (!now->around || !(now->base > 1e-9f || goal->base > 1e-9f))
			continue;
		if (voice->jumping[t] == 1)
		{
			open1 = MAX (open0 - 0.5f, 0.0f);
			if (open0 <= 0.0f || now->base <= 1e-9f)
			{
				voice->jumping[t] = 0;
				*now = *goal;
				voice->slope[t] = voice->late_slope[t][0] = voice->late_slope[t][1] = 0.0f;
				open1 = 0.5f;
				voice->open[t] = 0.0f;
				memcpy (voice->way[t], goal->toward, sizeof voice->way[t]);
				if (!now->around)
				{
					/* from the next block on it is render_taps()'s */
					for (s = 0; s < N_STAGES; s++)
						voice->low[s][2u * t] = voice->low[s][2u * t + 1u] = 0.0f;
					continue;
				}
			}
		}
		else
			open1 = MIN (open0 + 0.5f, 1.0f);
		if (heard == 0)
			memset (x, 0, sizeof x);
		heard |= 1u << t;
		memcpy (from[t], voice->way[t], sizeof from[t]);
		delay0 = now->delay;
		if (voice->jumping[t] != 1)
		{
			const gfloat part = voice->ramp > 1.0f ? 1.0f / voice->ramp : 1.0f;

			delay0 = advance (&now->delay, goal->delay, voice->slope[t], voice->ramp);
			for (k = 0; k < 3; k++)
				voice->way[t][k] += part * (goal->toward[k] - voice->way[t][k]);
		}
		read_line (self, voice, delay0, now->delay, &x[0][t], N_TAPS);
		gain[t] = now->base * voice->open[t];
		for (s = 0; s < N_SHELVES; s++)
		{
			const gfloat before = voice->jumping[t] ? now->shelf[s] : glide (&now->shelf[s], goal->shelf[s], share);

			high[s][t] = before - 1.0f;
			high_step[s][t] = (now->shelf[s] - before) / (gfloat) AIR_BLOCK;
			pole[s][t] = pole_of (s, now->shelf[s], self->rate);
			low[s][t] = voice->low[s][2u * t];
		}
		if (!voice->jumping[t])
			(void) glide (&now->base, goal->base, share);
		if (goal->base <= 1e-9f && now->base < 1e-7f)
			now->base = 0.0f;
		gain_step[t] = (now->base * open1 - gain[t]) / (gfloat) AIR_BLOCK;
		voice->open[t] = open1;
	}
	if (heard == 0)
		return;
	shape_lanes (x, high, high_step, pole, low, gain, gain_step);
	for (t = 0; t < N_TAPS; t++)
	{
		gfloat y[AIR_BLOCK];
		gfloat sum = 0.0f;

		if (!(heard >> t & 1u))
			continue;
		for (s = 0; s < N_SHELVES; s++)
			voice->low[s][2u * t] = low[s][t];
		for (i = 0; i < AIR_BLOCK; i++)
		{
			y[i] = x[i][t];
			sum += y[i] * y[i];
		}
		if (t < N_FIRST)
			voice->loud[t] += 0.1f * (sum / (gfloat) AIR_BLOCK - voice->loud[t]);
		if (t < N_FIRST && voice->own[t] > 0)
		{
			Own         *own = &self->owns[voice->own[t] - 1u];
			const gfloat before = own->share;
			gfloat       step;
			gfloat       mine[AIR_BLOCK];

			own->share = own->leaves ? MAX (before - 0.25f, 0.0f) : MIN (before + 0.25f, 1.0f);
			step = (own->share - before) / (gfloat) AIR_BLOCK;
			for (i = 0; i < AIR_BLOCK; i++)
			{
				mine[i] = y[i] * (before + step * (gfloat) i);
				y[i] -= mine[i];
			}
			lrg_binaural_add (binaural, voice->own[t] - 1u, mine, voice->way[t]);
			if (before >= 1.0f && own->share >= 1.0f)
				continue;
		}
		lrg_binaural_add_around (binaural, y, from[t], voice->way[t]);
	}
	voice->begun = TRUE;
}

/* Who has a filter of its own: the loudest.  One that is quieter only gives it up
 * for another that is twice as loud, and both are faded. */
static void
share_filters (LrgAirSound *self,
               LrgBinaural *binaural)
{
	const guint n = (guint) CLAMP (g_atomic_int_get (&self->max_own), 0, (gint) MOST_OWN);
	gboolean    leaving = FALSE;
	guint       quietest = MOST_OWN;
	guint       k;

	for (k = 0; k < MOST_OWN; k++)
	{
		Own   *own = &self->owns[k];
		Voice *voice;

		if (!own->taken)
			continue;
		voice = &self->voices[own->voice];
		if (own->leaves && own->share <= 0.0f)
		{
			voice->own[own->tap] = 0;
			own->taken = FALSE;
			continue;
		}
		if (k >= n || !voice->now[own->tap].around || (voice->now[own->tap].base <= 1e-9f && voice->goal[own->tap].base <= 1e-9f))
		{
			own->leaves = TRUE;
			/* nothing is heard of it that could be faded */
			if (voice->now[own->tap].base <= 1e-9f || !voice->now[own->tap].around)
				own->share = 0.0f;
		}
		leaving |= own->leaves;
		if (!own->leaves && (quietest == MOST_OWN
		                     || voice->loud[own->tap] < self->voices[self->owns[quietest].voice].loud[self->owns[quietest].tap]))
			quietest = k;
	}
	for (;;)
	{
		Voice *best = NULL;
		gfloat most = -1.0f;
		guint  which = 0;
		guint  tap = 0;
		guint  i;
		guint  t;

		for (i = 0; i < self->max_sounds; i++)
		{
			Voice *voice = &self->voices[i];

			if (!voice->used || !voice->planned)
				continue;
			for (t = 0; t < N_FIRST; t++)
			{
				const gfloat loud = voice->begun ? voice->loud[t] : voice->goal[t].base * voice->goal[t].base * voice->scale * voice->scale;

				if (voice->own[t] > 0 || !voice->goal[t].around || !voice->now[t].around || voice->goal[t].base <= 1e-9f || loud <= most)
					continue;
				most = loud;
				best = voice;
				which = i;
				tap = t;
			}
		}
		if (best == NULL)
			return;
		for (k = 0; k < n && (self->owns[k].taken || !lrg_binaural_is_idle (binaural, k)); k++)
			;
		if (k == n)
		{
			if (!leaving && quietest < MOST_OWN && best->begun
			    && most > 4.0f * self->voices[self->owns[quietest].voice].loud[self->owns[quietest].tap])
				self->owns[quietest].leaves = TRUE;
			return;
		}
		self->owns[k].taken = TRUE;
		self->owns[k].voice = which;
		self->owns[k].tap = tap;
		self->owns[k].leaves = FALSE;
		/* a sound that begins has it from its first sample on */
		self->owns[k].share = best->begun ? 0.0f : 1.0f;
		best->own[tap] = k + 1u;
	}
}

/* What a sound gives to the responses. */
static void
render_sends (LrgAirSound *self,
              Voice       *voice)
{
	const gfloat share = 1.0f - expf (-(gfloat) AIR_BLOCK / ((gfloat) self->rate * GLIDE));
	guint        s;
	guint        i;

	for (s = 0; s < N_SENDS; s++)
	{
		Send  *send = &voice->sends[s];
		Slot  *slot;
		gfloat x[AIR_BLOCK];
		gfloat g0;
		gfloat d0;
		gfloat step;

		if (send->slot < 0)
			continue;
		if (send->gain <= 1e-7f && send->goal <= 0.0f)
		{
			send->slot = -1;
			continue;
		}
		slot = &self->slots[send->slot];
		/* one that jumped is nearly silent before it is let go */
		if (send->jumping)
		{
			g0 = glide (&send->gain, 0.0f, 0.5f);
			d0 = send->delay;
			if (send->gain < 1e-3f * MAX (send->goal, 1e-6f))
			{
				send->delay = d0 = send->delay_goal;
				send->slope = 0.0f;
				send->jumping = FALSE;
			}
		}
		else
		{
			g0 = glide (&send->gain, send->goal, share);
			d0 = send->goal > 0.0f ? advance (&send->delay, send->delay_goal, send->slope, voice->ramp) : send->delay;
		}
		read_line (self, voice, d0, send->delay, x, 1);
		step = (send->gain - g0) / (gfloat) AIR_BLOCK;
		for (i = 0; i < AIR_BLOCK; i++)
			slot->input[i] += x[i] * (g0 + step * (gfloat) i);
		slot->fed = TRUE;
	}
}

static void
render_slot (LrgAirSound *self,
             LrgBinaural *binaural,
             Slot        *slot,
             gfloat      *out)
{
	const gfloat share = 1.0f - expf (-(gfloat) AIR_BLOCK / ((gfloat) self->rate * GLIDE));
	gfloat       late[2][AIR_BLOCK];
	/* the game may have put it there just now */
	AirConvolver *convolver = g_atomic_pointer_get (&slot->convolver);
	AirFilter    *old;
	gfloat        open0;
	gfloat        open1;
	guint        ear;
	guint        i;

	if (convolver == NULL)
		return;
	old = _lrg_air_convolver_steal (convolver);
	if (old != NULL)
		(void) give_back (self, GONE_FILTER, 0, 0, old, NULL);
	if (slot->has_waiting && !_lrg_air_convolver_is_busy (convolver))
	{
		_lrg_air_convolver_change (convolver, slot->waiting, FADE_BLOCKS);
		slot->waiting = NULL;
		slot->has_waiting = FALSE;
	}
	memcpy (slot->early, slot->early + AIR_BLOCK, AIR_BLOCK * sizeof (gfloat));
	memset (slot->early + AIR_BLOCK, 0, AIR_BLOCK * sizeof (gfloat));
	memset (late, 0, sizeof late);
	if (!slot->fed)
		memset (slot->input, 0, sizeof slot->input);
	if (!_lrg_air_convolver_run (convolver, slot->input, slot->early + AIR_BLOCK, late[0], late[1]))
	{
		if (!slot->loud)
		{
			slot->now = slot->goal;
			slot->shade_low[0] = slot->shade_low[1] = 0.0f;
		}
		slot->loud = FALSE;
	}
	else
		slot->loud = TRUE;
	memset (slot->input, 0, sizeof slot->input);
	slot->fed = FALSE;
	/* what comes first has a direction */
	if (slot->now.around != slot->goal.around && !slot->loud)
		slot->now = slot->goal;
	open0 = slot->shut;
	slot->shut = slot->now.around != slot->goal.around ? 1.0f : 0.0f;
	open0 = 1.0f - open0;
	open1 = 1.0f - slot->shut;
	if (slot->now.around)
	{
		gfloat from[3];

		if (!slot->placed)
			memcpy (slot->way, slot->now.toward, sizeof slot->way);
		slot->placed = slot->loud;
		memcpy (from, slot->way, sizeof from);
		if (slot->goal.around)
			for (i = 0; i < 3; i++)
				slot->way[i] += share * (slot->goal.toward[i] - slot->way[i]);
		if (slot->loud && binaural != NULL)
		{
			gfloat y[AIR_BLOCK];

			/* as late as render_taps() would have it */
			for (i = 0; i < AIR_BLOCK; i++)
				y[i] = slot->early[AIR_BLOCK - TAPS / 2 + i] * (open0 + (open1 - open0) * (gfloat) i / (gfloat) AIR_BLOCK);
			lrg_binaural_add_around (binaural, y, from, slot->way);
		}
		for (ear = 0; ear < 2; ear++)
			for (i = 0; i < AIR_BLOCK; i++)
				out[2u * i + ear] += late[ear][i];
		if (slot->shut >= 1.0f)
		{
			slot->now = slot->goal;
			slot->shade_low[0] = slot->shade_low[1] = 0.0f;
		}
		return;
	}
	slot->placed = FALSE;
	for (ear = 0; ear < 2; ear++)
	{
		const gfloat late0 = glide (&slot->now.late[ear], slot->goal.late[ear], share);
		const gfloat pan0 = glide (&slot->now.pan[ear], slot->goal.pan[ear], share);
		const gfloat shade0 = glide (&slot->now.shade[ear], slot->goal.shade[ear], share);
		const gfloat pole = pole_of (N_SHELVES, 1.0f, self->rate);
		gfloat       low = slot->shade_low[ear];

		for (i = 0; i < AIR_BLOCK; i++)
		{
			const gfloat t = (gfloat) i / (gfloat) AIR_BLOCK;
			const gfloat at = (gfloat) (AIR_BLOCK + i) - TAPS / 2 - (late0 + (slot->now.late[ear] - late0) * t);
			const guint  base = (guint) at;
			const guint  p = (guint) ((at - (gfloat) base) * PHASES);
			gfloat       v = 0.0f;
			guint        k;

			for (k = 0; k < TAPS; k++)
				v += slot->early[base + k - (guint) (TAPS / 2 - 1)] * self->sinc[p][k];
			low += pole * (v - low);
			v += (shade0 + (slot->now.shade[ear] - shade0) * t - 1.0f) * (v - low);
			if (open0 < 1.0f || open1 < 1.0f)
				v *= open0 + (open1 - open0) * t;
			out[2u * i + ear] += v * (pan0 + (slot->now.pan[ear] - pan0) * t) + late[ear][i];
		}
		slot->shade_low[ear] = low;
	}
	if (slot->shut >= 1.0f)
		slot->now = slot->goal;
}

/* What fades out must not end in numbers too small for the processor's fast
 * way: they count as nothing while a block is rendered. */
static inline guint64
begin_fast (void)
{
#if defined (__SSE__)
	const guint64 before = _mm_getcsr ();

	_mm_setcsr ((guint) before | 0x8040u);
	return before;
#elif defined (__aarch64__) && defined (__GNUC__)
	guint64 before;

	__asm__ __volatile__ ("mrs %0, fpcr" : "=r" (before));
	__asm__ __volatile__ ("msr fpcr, %0" : : "r" (before | (G_GUINT64_CONSTANT (1) << 24)));
	return before;
#else
	return 0;
#endif
}

static inline void
end_fast (guint64 before)
{
#if defined (__SSE__)
	_mm_setcsr ((guint) before);
#elif defined (__aarch64__) && defined (__GNUC__)
	__asm__ __volatile__ ("msr fpcr, %0" : : "r" (before));
#else
	(void) before;
#endif
}

static void
render_block (LrgAirSound *self)
{
	/* once it is there it stays */
	LrgBinaural  *binaural = g_atomic_pointer_get (&self->binaural);
	const guint64 state = begin_fast ();
	const gint64 start = g_get_monotonic_time ();
	guint        i;
	gint         took;

	memset (self->block, 0, sizeof self->block);
	{
		/* Blocks come in bursts, but on average as fast as they are played:
		 * the mean of when they are made is a clock without steps. */
		const gdouble now = (gdouble) self->made - (gdouble) start * 1e-6 * self->rate;
		const gdouble share = MAX (1.0 / (self->n_offset + 1.0), AIR_BLOCK / (CLOCK * self->rate));

		if (self->n_offset == 0 || fabs (now - self->offset[0]) > 0.25 * self->rate)
		{
			self->offset[0] = self->offset[1] = now;
			self->n_offset = 0;
		}
		self->offset[0] += (now - self->offset[0]) * share;
		self->offset[1] += (self->offset[0] - self->offset[1]) * share;
		self->n_offset = MIN (self->n_offset + 1u, 100000u);
	}
	read_messages (self);
	if (binaural != NULL)
		share_filters (self, binaural);
	for (i = 0; i < self->max_sounds; i++)
	{
		Voice *voice = &self->voices[i];

		/* until there is a way for it, it waits */
		if (!voice->used || !voice->planned)
			continue;
		feed (self, voice);
		if (binaural != NULL)
			render_around (self, binaural, voice);
		render_taps (self, voice, self->block);
		render_sends (self, voice);
		voice->ramp -= 1.0f;
		if (is_heard (self, voice)
		    && give_back (self, GONE_SOUND, i, voice->id, voice->samples, voice->source))
		{
			leave_filters (self, voice);
			voice->used = FALSE;
			voice->samples = NULL;
			voice->source = NULL;
		}
	}
	for (i = 0; i < MAX_SLOTS; i++)
		render_slot (self, binaural, &self->slots[i], self->block);
	if (binaural != NULL)
		(void) lrg_binaural_render (binaural, self->block);
	end_fast (state);
	self->made += AIR_BLOCK;
	took = (gint) MIN ((g_get_monotonic_time () - start) * 10, 1000000);
	if (g_atomic_int_get (&self->load_n) > 20000)
	{
		/* nobody asks: the sum would wrap after a quarter of an hour */
		g_atomic_int_set (&self->load_n, 0);
		g_atomic_int_set (&self->load_sum, 0);
	}
	g_atomic_int_add (&self->load_sum, took);
	g_atomic_int_inc (&self->load_n);
	if (took > g_atomic_int_get (&self->load_worst))
		g_atomic_int_set (&self->load_worst, took);
}

void
lrg_air_sound_render_pressure (LrgAirSound *self,
                               gfloat      *out,
                               guint        frames,
                               guint        channels)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self) && out != NULL);
	g_return_if_fail (channels == 1 || channels == 2);

	if (g_atomic_int_compare_and_exchange (&self->cut, 1, 0))
		memset (self->block, 0, sizeof self->block);
	while (frames > 0)
	{
		const gfloat *from;
		guint         n;
		guint         i;

		if (self->block_left == 0)
		{
			render_block (self);
			self->block_left = AIR_BLOCK;
		}
		n = MIN (frames, self->block_left);
		from = self->block + 2u * (AIR_BLOCK - self->block_left);
		if (channels == 2)
			for (i = 0; i < 2u * n; i++)
				out[i] += from[i];
		else
			for (i = 0; i < n; i++)
				out[i] += from[2u * i];
		out += n * channels;
		frames -= n;
		self->block_left -= n;
		g_atomic_int_add (&self->handed, (gint) n);
	}
}

void
_lrg_air_plain_ear (gfloat *samples,
                    guint   n,
                    gfloat  full_scale)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gfloat v = samples[i] / full_scale;
		const gfloat size = fabsf (v);

		/* straight to a half, then never quite one */
		samples[i] = size <= 0.5f ? v : (v > 0.0f ? 1.0f : -1.0f) * (0.5f + 0.5f * tanhf (2.0f * (size - 0.5f)));
	}
}

/* What comes out of the ear, at the system's own rate: @out is overwritten. */
static void
render_heard (LrgAirSound *self,
              gfloat      *out,
              guint        frames,
              guint        channels)
{
	memset (out, 0, frames * channels * sizeof (gfloat));
	lrg_air_sound_render_pressure (self, out, frames, channels);
	_lrg_air_immersion_run (&self->immersion, out, frames, channels, self->rate);
	if (self->ear != NULL)
		self->ear (out, frames, channels, self->rate, self->ear_data);
	else
		_lrg_air_plain_ear (out, frames * channels, self->full_scale);
}

/* Half of a sinc in a window of Blackman's: with 32 crossings and its middle at
 * 0.92 it is level to 0.83 of half the lower rate, 18.3 kHz at 44100, and 74 dB
 * down where the other rate begins to fold. */
static const gfloat *
sinc_table (void)
{
	static gfloat table[CROSSINGS * FINENESS + 2];
	static gsize  ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i <= CROSSINGS * FINENESS; i++)
		{
			const gdouble x = G_PI * i / FINENESS;
			const gdouble w = x / CROSSINGS;

			table[i] = (gfloat) ((i == 0 ? 1.0 : sin (x) / x) * (0.42 + 0.5 * cos (w) + 0.08 * cos (2.0 * w)));
		}
		g_once_init_leave (&ready, 1);
	}
	return table;
}

/* The same for a mixer with another rate.  The place of each sample is counted in
 * whole numbers, so it is as right after a day as after a second. */
static AIR_HOT void
render_at_rate (LrgAirSound *self,
                gfloat      *out,
                guint        frames,
                guint        channels,
                guint        rate)
{
	const gfloat *table = sinc_table ();
	/* a little below the lower of the two rates' half */
	const gfloat  scale = 0.92f * MIN ((gfloat) rate / (gfloat) self->rate, 1.0f);
	const gint    half = (gint) ceilf (CROSSINGS / scale);
	guint         i;

	if (self->history_rate != rate || self->history_channels != channels)
	{
		memset (self->history, 0, sizeof self->history);
		self->history_rate = rate;
		self->history_channels = channels;
		/* as if there had been silence before */
		self->history_n = self->history_at = HISTORY;
		self->history_part = 0;
	}
	for (i = 0; i < frames; i++)
	{
		const gfloat part = (gfloat) self->history_part / (gfloat) rate;
		gfloat       sum[2] = { 0.0f, 0.0f };
		gint         k;
		guint        c;

		while (self->history_n <= self->history_at + (guint) half)
		{
			gfloat fresh[2u * AIR_BLOCK];
			guint  f;

			render_heard (self, fresh, AIR_BLOCK, channels);
			for (f = 0; f < AIR_BLOCK; f++, self->history_n++)
				for (c = 0; c < channels; c++)
					self->history[(self->history_n % HISTORY) * 2u + c] = fresh[f * channels + c];
		}
		for (k = 1 - half; k <= half; k++)
		{
			const gfloat *x = &self->history[((self->history_at + (guint64) (gint64) k) % HISTORY) * 2u];
			const gfloat  at = fabsf ((gfloat) k - part) * scale * FINENESS;
			const guint   p = (guint) at;
			gfloat        w;

			if (p >= CROSSINGS * FINENESS)
				continue;
			w = table[p] + (at - (gfloat) p) * (table[p + 1u] - table[p]);
			sum[0] += x[0] * w;
			sum[1] += x[1] * w;
		}
		for (c = 0; c < channels; c++)
			out[i * channels + c] += sum[c] * scale;
		self->history_part += self->rate;
		self->history_at += self->history_part / rate;
		self->history_part %= rate;
	}
}

static gboolean
lrg_air_sound_render (LrgAudioSource *source,
                      gfloat         *out,
                      guint           frames,
                      guint           channels,
                      guint           sample_rate)
{
	LrgAirSound *self = LRG_AIR_SOUND (source);

	if (channels < 1 || channels > 2 || sample_rate < 8000)
		return TRUE;
	if (sample_rate != self->rate)
	{
		render_at_rate (self, out, frames, channels, sample_rate);
		return TRUE;
	}
	while (frames > 0)
	{
		gfloat      part[2u * AIR_BLOCK];
		const guint n = MIN (frames, AIR_BLOCK);
		guint       i;

		render_heard (self, part, n, channels);
		for (i = 0; i < n * channels; i++)
			out[i] += part[i];
		out += n * channels;
		frames -= n;
	}
	return TRUE;
}

static void
lrg_air_sound_reset (LrgAudioSource *source)
{
	/* this may be the audio thread: the planner does it */
	g_atomic_int_set (&LRG_AIR_SOUND (source)->ends, 1);
}

static void
lrg_air_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_air_sound_render;
	iface->reset = lrg_air_sound_reset;
}

/* ==========================================================================
 * Planning: arrivals
 * ========================================================================== */

typedef struct
{
	gfloat     position[3];
	gfloat     forward[3];
	gfloat     right[3];
	LrgAirEars ears;
} Head;

/* What each ear makes of a direction: Woodworth's way round a ball, and the
 * shadow of one by Brown and Duda (1998). */
static void
place_around (const Head   *head,
              const gfloat *toward,
              guint         rate,
              TapPlan      *plan)
{
	const gfloat side = CLAMP (toward[0] * head->right[0] + toward[1] * head->right[1] + toward[2] * head->right[2], -1.0f, 1.0f);
	guint        ear;

	plan->around = head->ears == LRG_AIR_EARS_BINAURAL;
	memcpy (plan->toward, toward, sizeof plan->toward);
	for (ear = 0; ear < 2; ear++)
	{
		const gfloat facing = ear == 0 ? -side : side;            /* 1: straight into this ear */
		const gfloat angle = acosf (facing);

		plan->late[ear] = 0.0f;
		plan->shade[ear] = 1.0f;
		plan->pan[ear] = 1.0f;
		if (head->ears == LRG_AIR_EARS_HEADPHONES)
		{
			/* from the plane that touches the head on, so never below 0 */
			plan->late[ear] = HEAD / SPEED * (gfloat) rate
			                  * (1.0f + (angle < 0.5f * (gfloat) G_PI ? -facing : angle - 0.5f * (gfloat) G_PI));
			plan->shade[ear] = 1.05f + 0.95f * cosf (angle / (150.0f / 180.0f));
		}
		else if (head->ears == LRG_AIR_EARS_SPEAKERS)
			plan->pan[ear] = G_SQRT2 * sinf (0.25f * (gfloat) G_PI * (1.0f + facing));
	}
}

/* The gains of eight octaves as a base and four shelves.  Shelves are not
 * steep, so what each has to do is found by looking at what they do together
 * at 63 and 250 Hz, 1, 4 and 8 kHz. */
static void
shape (const gfloat *loss,
       gfloat        gain,
       TapPlan      *plan)
{
	static const guint at[N_STAGES] = { 0, 2, 4, 6, 7 };
	gfloat             goal[N_STAGES];
	gfloat             level[N_STAGES];
	guint              round;
	guint              i;
	guint              s;

	/* what is between two of them counts too */
	goal[0] = -(0.75f * loss[0] + 0.25f * loss[1]);
	goal[1] = -(0.25f * loss[1] + 0.5f * loss[2] + 0.25f * loss[3]);
	goal[2] = -(0.25f * loss[3] + 0.5f * loss[4] + 0.25f * loss[5]);
	goal[3] = -(0.25f * loss[5] + 0.75f * loss[6]);
	goal[4] = -loss[7];
	memcpy (level, goal, sizeof level);
	for (round = 0; round < 4; round++)
	{
		gfloat found[N_STAGES];

		for (i = 0; i < N_STAGES; i++)
		{
			const gfloat f = lrg_air_band_frequency (at[i]);

			found[i] = level[0];
			for (s = 0; s < N_SHELVES; s++)
			{
				const gfloat g = powf (10.0f, 0.05f * CLAMP (level[s + 1u] - level[s], -36.0f, 36.0f));
				const gfloat pole = shelf_at[s] * sqrtf (CLAMP (g, 0.01f, 4.0f));

				found[i] += 10.0f * log10f ((g * g * f * f + pole * pole) / (f * f + pole * pole));
			}
		}
		for (i = 0; i < N_STAGES; i++)
			level[i] += 0.9f * (goal[i] - found[i]);
	}
	plan->base = gain * powf (10.0f, 0.05f * level[0]);
	for (s = 0; s < N_SHELVES; s++)
		plan->shelf[s] = powf (10.0f, 0.05f * CLAMP (level[s + 1u] - level[s], -36.0f, 36.0f));
}

/* Decibels a sound has less in a direction, in each octave. */
static void
add_directivity (const Sound  *sound,
                 const gfloat *away,
                 gfloat       *loss)
{
	gfloat cosine = 0.0f;
	gfloat at;
	guint  a;
	guint  b;
	guint  k;

	if (!sound->directed)
		return;
	for (k = 0; k < 3; k++)
		cosine += away[k] * sound->forward[k];
	at = acosf (CLAMP (cosine, -1.0f, 1.0f)) * (gfloat) ((LRG_AIR_N_ANGLES - 1) / G_PI);
	a = MIN ((guint) at, LRG_AIR_N_ANGLES - 2u);
	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		loss[b] -= sound->directivity[b][a] + (sound->directivity[b][a + 1u] - sound->directivity[b][a]) * (at - (gfloat) a);
}

/* What it gives to all sides, against its front: the octaves from 250 Hz to 4
 * kHz on average, because one response is shared by many sounds. */
static gfloat
power_of (const Sound *sound)
{
	gdouble sum = 0.0;
	gdouble all = 0.0;
	guint   a;
	guint   b;

	if (!sound->directed)
		return 1.0f;
	for (a = 0; a < LRG_AIR_N_ANGLES; a++)
	{
		const gdouble w = a == 0 || a + 1 == LRG_AIR_N_ANGLES ? 0.034 : sin (G_PI * a / (LRG_AIR_N_ANGLES - 1));

		for (b = 2; b < 7; b++)
		{
			sum += w * pow (10.0, 0.1 * sound->directivity[b][a]);
			all += w;
		}
	}
	return (gfloat) sqrt (sum / all);
}

/* Puts an echo into the tap that had it before, or a free one. */
static guint
tap_for (Sound        *sound,
         gfloat        length,
         const gfloat *toward,
         guint         taken)
{
	guint  best = N_TAPS;
	gfloat least = 1.0f + sound->moved;
	guint  t;

	for (t = 2; t < N_TAPS; t++)
	{
		const gfloat apart = fabsf (sound->lengths[t] - length);
		const gfloat same = sound->ways[t][0] * toward[0] + sound->ways[t][1] * toward[1] + sound->ways[t][2] * toward[2];

		if (!(taken >> t & 1u) && sound->lengths[t] > 0.0f && same > 0.9f && apart < least)
		{
			least = apart;
			best = t;
		}
	}
	for (t = 2; t < N_TAPS && best == N_TAPS; t++)
		if (!(taken >> t & 1u) && sound->lengths[t] <= 0.0f)
			best = t;
	return best;
}

static gfloat
distance3 (const gfloat *a,
           const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* How late a way of @length makes what is heard now.  It left the source some
 * time ago, when that was elsewhere: this makes the pitch of what comes nearer
 * c / (c - v) and not (c + v) / c. */
static gfloat
delay_of (const Sound  *sound,
          gfloat        length,
          const gfloat *away)
{
	const gfloat toward = sound->velocity[0] * away[0] + sound->velocity[1] * away[1] + sound->velocity[2] * away[2];

	return length / (sound->speed - CLAMP (toward, -3.0f * SPEED, 0.8f * sound->speed));
}

/* The speed of sound in the air at a point. */
static gfloat
speed_at (LrgAirState  *air,
          const gfloat *point,
          LrgAirSample *out)
{
	(void) lrg_air_state_sample (air, point, out);
	/* in space nothing is heard, but nothing is divided by 0 either */
	if (!(out->pressure > 1.0 && isfinite (out->velocity[0] + out->velocity[1] + out->velocity[2])))
	{
		memset (out->velocity, 0, sizeof out->velocity);
		return SPEED;
	}
	return (gfloat) CLAMP (lrg_air_sample_get_speed_of_sound (out), 150.0, 1300.0);
}

/* How fast a sound gets from its source to the listener: the mean of the air
 * at both ends, and what the wind adds along the way.  It follows slowly, for
 * a gust is not heard as pitch. */
static void
find_speed (Sound              *sound,
            LrgAirState        *air,
            const Head         *head,
            gfloat              seconds)
{
	const gfloat length = distance3 (sound->at, head->position);
	LrgAirSample a;
	LrgAirSample b;
	gfloat       speed = SPEED;
	guint        k;

	if (air != NULL)
	{
		gfloat wind = 0.0f;

		speed = 0.5f * (speed_at (air, sound->at, &a) + speed_at (air, head->position, &b));
		for (k = 0; k < 3 && length > 1.0f; k++)
			wind += 0.5f * (a.velocity[k] + b.velocity[k]) * (head->position[k] - sound->at[k]) / length;
		speed += CLAMP (wind, -0.3f * speed, 0.3f * speed);
	}
	if (sound->speed <= 0.0f)
		sound->speed = speed;
	else
		sound->speed += (speed - sound->speed) * (1.0f - expf (-MAX (seconds, 0.0f) / WARMING));
}

/* How a sound moves, from where it was at the last two updates. */
static void
find_velocity (Sound  *sound,
               gint64  now)
{
	const gfloat seconds = (gfloat) (now - sound->when) * 1e-6f;
	gfloat       far;
	guint        k;

	sound->moved = 0.0f;
	if (!sound->started)
	{
		memcpy (sound->was, sound->seen, sizeof sound->was);
		sound->when = now;
		return;
	}
	if (seconds <= 0.0f)
		return;
	far = distance3 (sound->seen, sound->was);
	if (far < FASTEST * seconds)
		sound->moved = far;
	for (k = 0; k < 3; k++)
	{
		/* a jump is no movement */
		const gfloat v = sound->moved > 0.0f && seconds < 0.5f ? (sound->seen[k] - sound->was[k]) / seconds : 0.0f;

		sound->velocity[k] += (v - sound->velocity[k]) * (1.0f - expf (-seconds / 0.05f));
	}
	memcpy (sound->was, sound->seen, sizeof sound->was);
	sound->when = now;
}

/* The arrivals of a sound; returns how late the first is.  @top: what is below comes from waves, so echoes
 * only count above; @arrival: how much of the first arrival is not in them. */
static gfloat
plan_arrivals (LrgAirSound *self,
               Sound       *sound,
               const Head  *head,
               const Zone  *zone,
               Message     *message)
{
	const gfloat rate = (gfloat) self->rate;
	LrgAirPath   path;
	gboolean     has_path = TRUE;
	gfloat       beside[LRG_AIR_N_BANDS];
	gfloat       sight = 1.0f;
	gfloat       length;
	gfloat       late;
	gfloat       loss[LRG_AIR_N_BANDS];
	guint        taken = 0;
	guint        t;
	guint        k;

	memset (message->taps, 0, sizeof message->taps);
	message->jumps = 0;
	if (self->paths != NULL)
	{
		has_path = lrg_air_paths_find (self->paths, sound->at, &path);
		sight = _lrg_air_paths_get_sight (self->paths, sound->at, beside);
	}
	else
	{
		memset (&path, 0, sizeof path);
		path.in_sight = TRUE;
		path.length = MAX (distance3 (sound->at, head->position), 0.01f);
		for (k = 0; k < 3; k++)
		{
			path.toward[k] = (sound->at[k] - head->position[k]) / path.length;
			path.away[k] = -path.toward[k];
		}
		for (k = 0; k < LRG_AIR_N_BANDS; k++)
			path.loss[k] = lrg_air_attenuation (lrg_air_band_frequency (k), 293.15f, 0.5f, 101325.0f) * path.length;
	}
	length = has_path ? path.length : distance3 (sound->at, head->position);
	late = has_path ? delay_of (sound, length, path.away) : length / sound->speed;

	if (has_path)
	{
		/* the waves have what bends into places out of sight; at the edge of
		 * sight one goes over into the other */
		const gboolean waves = zone != NULL && zone->ready && zone->top > 0.0f;
		const gfloat   mine = waves ? sight + (1.0f - sight) * zone->arrival : 1.0f;

		memcpy (loss, path.loss, sizeof loss);
		for (k = 0; k < LRG_AIR_N_BANDS && sight < 1.0f && path.in_sight; k++)
			if (!waves || lrg_air_band_frequency (k) > zone->top)
				loss[k] += beside[k];
		add_directivity (sound, path.away, loss);
		shape (loss, sound->gain * mine / MAX (path.length, 0.1f), &message->taps[0]);
		message->taps[0].delay = delay_of (sound, path.length, path.away) * rate;
		place_around (head, path.toward, self->rate, &message->taps[0]);
		if (sound->lengths[0] <= 0.0f || fabsf (sound->lengths[0] - path.length) > JUMP * SPEED + sound->moved)
			message->jumps |= 1u;
		sound->lengths[0] = path.length;
	}
	else
		sound->lengths[0] = 0.0f;
	if (self->paths != NULL && (!has_path || !path.in_sight))
	{
		const gfloat straight = MAX (distance3 (sound->at, head->position), 0.1f);
		gfloat       toward[3];
		gfloat       away[3];

		if (lrg_air_snapshot_get_wall_loss (lrg_air_paths_get_snapshot (self->paths), sound->at, head->position, loss) > 0
		    && loss[0] < 80.0f)
		{
			for (k = 0; k < 3; k++)
			{
				toward[k] = (sound->at[k] - head->position[k]) / straight;
				away[k] = -toward[k];
			}
			add_directivity (sound, away, loss);
			shape (loss, sound->gain / straight, &message->taps[1]);
			message->taps[1].delay = delay_of (sound, straight, away) * rate;
			place_around (head, toward, self->rate, &message->taps[1]);
			if (sound->lengths[1] <= 0.0f || fabsf (sound->lengths[1] - straight) > JUMP * SPEED + sound->moved)
				message->jumps |= 2u;
			sound->lengths[1] = straight;
		}
		else
			sound->lengths[1] = 0.0f;
	}
	else
		sound->lengths[1] = 0.0f;
	if (self->paths != NULL && has_path && sight > 0.01f)
	{
		LrgAirEcho  echoes[N_TAPS - 2u];
		const guint n = lrg_air_paths_find_echoes (self->paths, sound->at, echoes, N_TAPS - 2u);
		guint       put[N_TAPS - 2u];
		guint       i;

		/* those that were there before choose first */
		for (i = 0; i < n; i++)
		{
			put[i] = tap_for (sound, echoes[i].length, echoes[i].toward, taken);
			if (put[i] < N_TAPS && sound->lengths[put[i]] > 0.0f)
				taken |= 1u << put[i];
			else
				put[i] = N_TAPS;
		}
		for (t = 2; t < N_TAPS; t++)
			if (!(taken >> t & 1u))
				sound->lengths[t] = 0.0f;
		for (i = 0; i < n; i++)
		{
			TapPlan *tap;

			if (put[i] == N_TAPS)
			{
				put[i] = tap_for (sound, echoes[i].length, echoes[i].toward, taken);
				if (put[i] == N_TAPS)
					continue;
				message->jumps |= 1u << put[i];
			}
			t = put[i];
			taken |= 1u << t;
			tap = &message->taps[t];
			memcpy (loss, echoes[i].loss, sizeof loss);
			add_directivity (sound, echoes[i].away, loss);
			/* below @top the waves have it: no low part, for a shelf up */
			if (zone != NULL && zone->ready && zone->top > 0.0f)
				for (k = 0; k < LRG_AIR_N_BANDS; k++)
					if (lrg_air_band_frequency (k) < zone->top)
						loss[k] += 24.0f;
			shape (loss, sound->gain * sight / MAX (echoes[i].length, 0.1f), tap);
			tap->delay = delay_of (sound, echoes[i].length, echoes[i].away) * rate;
			place_around (head, echoes[i].toward, self->rate, tap);
			sound->lengths[t] = echoes[i].length;
			memcpy (sound->ways[t], echoes[i].toward, sizeof sound->ways[t]);
		}
	}
	else
		for (t = 2; t < N_TAPS; t++)
			sound->lengths[t] = 0.0f;
	for (t = 0; t < N_TAPS; t++)
		if (message->taps[t].base <= 0.0f)
		{
			message->taps[t].delay = late * rate;
			message->taps[t].pan[0] = message->taps[t].pan[1] = 1.0f;
			message->taps[t].shade[0] = message->taps[t].shade[1] = 1.0f;
			for (k = 0; k < N_SHELVES; k++)
				message->taps[t].shelf[k] = 1.0f;
		}
	return late;
}

/* ==========================================================================
 * Planning: responses
 * ========================================================================== */

/* The zone a sound in @room plays in: its own while there are enough, else the
 * one of something close by.  @kept free zones are for rooms that have none. */
static gint
zone_for (LrgAirSound *self,
          Sound       *sound,
          guint        room,
          const Head  *head,
          guint        kept)
{
	const gfloat reach = MAX (0.5f, 0.12f * distance3 (sound->at, head->position));
	gint         best = -1;
	gfloat       least = G_MAXFLOAT;
	guint        i;

	if (sound->slot >= 0 && (guint) sound->slot < self->max_slots)
	{
		Zone *zone = &self->zones[sound->slot];

		if (zone->users == 0)
		{
			/* alone in it: it goes along */
			memcpy (zone->wanted, sound->at, sizeof zone->wanted);
			zone->room = room;
			return sound->slot;
		}
		if (zone->room == room && distance3 (zone->wanted, sound->at) < 1.5f * reach)
			return sound->slot;
	}
	for (i = 0; i < self->max_slots; i++)
	{
		const Zone  *zone = &self->zones[i];
		/* another room is another sound, however near it is */
		const gfloat far = distance3 (zone->wanted, sound->at) + (zone->room != room ? 1000.0f : 0.0f);

		if (zone->users > 0 && far < least)
		{
			least = far;
			best = (gint) i;
		}
	}
	if (best >= 0 && least < reach)
		return best;
	/* what was made for this very place and still is there: the next shot, the
	 * next step */
	for (i = 0; i < self->max_slots; i++)
	{
		Zone *zone = &self->zones[i];

		if (zone->users == 0 && zone->ready && zone->room == room && distance3 (zone->source, sound->at) < reach)
		{
			memcpy (zone->wanted, sound->at, sizeof zone->wanted);
			return (gint) i;
		}
	}
	/* the first of its room takes one of those that are kept */
	if (least >= 1000.0f)
		kept = 0;
	for (i = 0; i < self->max_slots; i++)
		if (self->zones[i].users == 0 && self->zones[i].loudness <= 0.0f)
		{
			if (kept > 0)
			{
				kept--;
				continue;
			}
			memcpy (self->zones[i].wanted, sound->at, sizeof sound->at);
			self->zones[i].room = room;
			return (gint) i;
		}
	/* rather something a little further off than what rings on in the slot of
	 * another place; but sooner that than another room */
	if (best >= 0 && least < 3.0f * reach)
		return best;
	{
		gint idle = -1;

		for (i = 0; i < self->max_slots; i++)
			if (self->zones[i].users == 0 && (idle < 0 || self->zones[i].loudness < self->zones[idle].loudness))
				idle = (gint) i;
		if (idle >= 0 && self->zones[idle].loudness < 0.1f * MAX (sound->gain * sound->peak, 1e-6f) / MAX (distance3 (sound->at, head->position), 0.5f))
		{
			memcpy (self->zones[idle].wanted, sound->at, sizeof sound->at);
			self->zones[idle].room = room;
			self->zones[idle].loudness = 0.0f;
			self->zones[idle].ready = FALSE;
			return idle;
		}
	}
	return best;
}

/* Samples a second to make the response of a zone with, in steps of 1 %. */
static guint
rate_for (LrgAirSound *self,
          const Zone  *zone,
          const Head  *head)
{
	gfloat       speed;
	LrgAirSample air;

	if (self->plan_air == NULL)
		return self->rate;
	speed = 0.5f * (speed_at (self->plan_air, zone->wanted, &air) + speed_at (self->plan_air, head->position, &air));
	/* a room full of helium is as far as this goes */
	return (guint) (0.01f * (gfloat) self->rate * roundf (100.0f * CLAMP (SPEED / speed, 0.33f, 1.5f)));
}

static void
plan_zone (LrgAirSound *self,
           guint        number,
           const Head  *head)
{
	Zone       *zone = &self->zones[number];
	AirImpulse *impulse;
	Message     message;
	gfloat      seconds = 3.0f;

	/* responses are made for 343.2 m/s.  Where sound is faster everything in
	 * them comes sooner and higher: they are made with fewer samples a second
	 * and played with as many as ever. */
	zone->rate = rate_for (self, zone, head);
	zone->point = head->ears == LRG_AIR_EARS_POINT;
	impulse = _lrg_air_impulse_new (self->store, self->paths, zone->wanted, head->position, zone->rate,
	                                seconds * MIN ((gfloat) self->rate / (gfloat) zone->rate, 1.0f));
	memset (&message, 0, sizeof message);
	message.kind = MESSAGE_RESPONSE;
	message.at = number;
	message.filter = _lrg_air_filter_new (impulse->early, impulse->n_early, impulse->left,
	                                      head->ears == LRG_AIR_EARS_POINT ? impulse->left : impulse->right, impulse->n_late,
	                                      (guint) (seconds * (gfloat) self->rate) / AIR_BLOCK + 2u);
	place_around (head, impulse->path.toward, self->rate, &message.first);
	memcpy (zone->source, zone->wanted, sizeof zone->source);
	memcpy (zone->listener, head->position, sizeof zone->listener);
	zone->serial = _lrg_air_snapshot_get_number (lrg_air_paths_get_snapshot (self->paths));
	zone->stamp = impulse->stamp;
	zone->made = g_get_monotonic_time ();
	zone->quality = impulse->quality;
	zone->top = impulse->top;
	zone->lead = impulse->lead * (gfloat) zone->rate / (gfloat) self->rate;
	zone->arrival = impulse->hidden_gain;
	if (send_message (self, &message))
		zone->ready = TRUE;
	else
	{
		/* nobody listens: next time */
		_lrg_air_filter_free (message.filter);
		zone->stamp = 0;
	}
	_lrg_air_impulse_free (impulse);
}

/* Relative humidity, by the formula of ISO 9613-1. */
static gfloat
humidity_of (const LrgAirSample *air)
{
	const gdouble most = 101325.0 * pow (10.0, -6.8346 * pow (273.16 / MAX (air->temperature, 100.0f), 1.261) + 4.6151);

	return (gfloat) CLAMP (lrg_air_sample_get_fraction (air, LRG_AIR_WATER_VAPOUR) * air->pressure / most, 0.0, 1.0);
}

/* Whether the response of a zone is for other places than it should be. */
static gfloat
staleness (LrgAirSound *self,
           const Zone  *zone,
           const Head  *head,
           guint64      serial,
           guint64      stamp)
{
	const gfloat length = distance3 (zone->wanted, head->position);
	const gfloat step = MAX (0.2f, 0.06f * length);
	gfloat       stale;

	if (zone->users == 0)
		return 0.0f;
	if (!zone->ready)
		return 1000.0f + zone->loudness;
	stale = MAX (distance3 (zone->source, zone->wanted), distance3 (zone->listener, head->position)) / step;
	if (zone->serial != serial)
		stale += 2.0f;
	/* a step of its rate is at the edge: two are not */
	if (ABS ((gint) zone->rate - (gint) rate_for (self, zone, head)) > (gint) self->rate / 70)
		stale += 1.5f;
	if (zone->point != (head->ears == LRG_AIR_EARS_POINT))
		stale += 1.5f;
	if (zone->stamp != stamp && g_get_monotonic_time () - zone->made > 200000)
		stale += 1.5f;
	else if (zone->stamp != stamp && self->offline)
		stale += 1.5f;
	return stale;
}

/* Takes back what the audio thread is done with. */
static void
collect (LrgAirSound *self)
{
	gint out = self->gone_out;

	while (out != g_atomic_int_get (&self->gone_in))
	{
		Gone *gone = &self->gone[(guint) out % RING];

		if (gone->kind == GONE_FILTER)
			_lrg_air_filter_free (gone->what);
		else if (gone->kind == GONE_SOUND)
		{
			g_free (gone->what);
			g_clear_object (&gone->source);
			g_mutex_lock (&self->lock);
			if (self->sounds[gone->at].id == gone->id)
			{
				self->sounds[gone->at].state = SOUND_FREE;
				self->sounds[gone->at].slot = -1;
			}
			g_mutex_unlock (&self->lock);
		}
		out++;
		g_atomic_int_set (&self->gone_out, out);
	}
}

/* A sound that wants a response. */
typedef struct
{
	guint    sound;
	guint    room;
	gboolean has;
	gfloat   loudness;
} Wish;

static gint
by_wish (gconstpointer a,
         gconstpointer b)
{
	const Wish *x = a;
	const Wish *y = b;

	if (x->has != y->has)
		return x->has ? -1 : 1;
	return (x->loudness < y->loudness) - (x->loudness > y->loudness);
}

/* With the lock. */
static void
end_sound (Sound *sound)
{
	if (sound->state == SOUND_NEW)
	{
		/* the audio thread does not know of it */
		g_clear_pointer (&sound->samples, g_free);
		g_clear_object (&sound->source);
		sound->state = SOUND_FREE;
	}
	else if (sound->state == SOUND_PLAYING)
		sound->state = SOUND_ENDING;
}

/* What measured ears need, when they are asked for the first time or with another
 * head; it takes some hundredths of a second. */
static void
find_head (LrgAirSound *self,
           Head        *head)
{
	g_autoptr(LrgHrtf) wanted = NULL;
	g_autofree gchar  *name = NULL;
	gboolean           changed;

	g_mutex_lock (&self->lock);
	wanted = self->head != NULL ? g_object_ref (self->head) : NULL;
	name = g_strdup (self->head_name);
	changed = self->new_head;
	self->new_head = FALSE;
	g_mutex_unlock (&self->lock);
	if (changed)
		self->headless = FALSE;
	if (wanted == NULL && name != NULL && (changed || (self->binaural == NULL && !self->headless)))
	{
		g_autoptr(GError) error = NULL;

		wanted = g_file_test (name, G_FILE_TEST_IS_REGULAR) ? lrg_hrtf_new_from_file (name, &error) : lrg_hrtf_new_named (name, &error);
		if (wanted == NULL)
			g_warning ("LrgAirSound: %s; \"ku100\" hears instead", error->message);
	}
	if (self->binaural == NULL && !self->headless)
	{
		g_autoptr(GError) error = NULL;
		LrgBinaural      *binaural = lrg_binaural_new (wanted, self->rate, MOST_OWN, &error);

		if (binaural != NULL)
		{
			g_mutex_lock (&self->lock);
			lrg_binaural_turn (binaural, self->forward, self->up);
			g_atomic_pointer_set (&self->binaural, binaural);
			g_mutex_unlock (&self->lock);
		}
		else
		{
			g_warning ("LrgAirSound: %s; a ball hears instead", error->message);
			self->headless = TRUE;
		}
	}
	else if (self->binaural != NULL && changed)
	{
		g_autoptr(LrgHrtf) usual = wanted != NULL ? g_object_ref (wanted) : lrg_hrtf_new_named ("ku100", NULL);

		if (usual != NULL)
			lrg_binaural_set_head (self->binaural, usual);
	}
	if (self->binaural == NULL)
		head->ears = LRG_AIR_EARS_HEADPHONES;
}

/* One round: every sound's arrivals, and the response that needs it most (all
 * of them with @all).  Returns whether more is to be done. */
static gboolean
plan (LrgAirSound *self,
      gboolean     all)
{
	g_autofree Sound          *sounds = NULL;
	g_autoptr(LrgAirSnapshot)  snapshot = NULL;
	g_autoptr(LrgAirResponses) store = NULL;
	Head                       head;
	Message                    message;
	guint64                    serial = 0;
	guint64                    stamp;
	gboolean                   has_listener;
	gboolean                   more = FALSE;
	gboolean                   new_grid;
	gboolean                   new_paths = FALSE;
	gboolean                   offline;
	gint64                     when;
	guint                      when_frames;
	guint                      want_slots;
	gfloat                     walked = 0.0f;
	guint                      i;
	guint                      k;

	g_mutex_lock (&self->planning);
	collect (self);
	g_mutex_lock (&self->lock);
	if (self->hush)
	{
		memset (&message, 0, sizeof message);
		message.kind = MESSAGE_HUSH;
		if (!send_message (self, &message))
		{
			/* nobody renders: what is new may not go before it */
			g_mutex_unlock (&self->lock);
			g_mutex_unlock (&self->planning);
			return FALSE;
		}
		self->hush = FALSE;
	}
	sounds = g_new (Sound, self->max_sounds);
	new_grid = self->new_grid;
	self->new_grid = FALSE;
	want_slots = self->want_slots;
	store = g_object_ref (self->responses);
	if (g_atomic_int_compare_and_exchange (&self->ends, 1, 0))
		for (i = 0; i < self->max_sounds; i++)
			end_sound (&self->sounds[i]);
	memcpy (sounds, self->sounds, self->max_sounds * sizeof (Sound));
	/* all of one moment: what was moved since belongs to the next */
	for (i = 0; i < self->max_sounds; i++)
		memcpy (sounds[i].at, sounds[i].seen, sizeof sounds[i].at);
	when = self->when;
	when_frames = self->when_frames;
	offline = self->offline;
	for (i = 0; i < self->max_sounds; i++)
		if (self->sounds[i].state == SOUND_NEW && self->heard)
		{
			/* from now on the message has them */
			self->sounds[i].state = SOUND_PLAYING;
			self->sounds[i].samples = NULL;
			self->sounds[i].source = NULL;
		}
	if (self->snapshot != NULL)
		snapshot = lrg_air_snapshot_ref (self->snapshot);
	g_clear_pointer (&self->plan_air, lrg_air_state_unref);
	if (self->air != NULL)
		self->plan_air = lrg_air_state_ref (self->air);
	memcpy (head.position, self->heard_at, sizeof head.position);
	memcpy (head.forward, self->faces, sizeof head.forward);
	head.right[0] = self->faces[1] * self->above[2] - self->faces[2] * self->above[1];
	head.right[1] = self->faces[2] * self->above[0] - self->faces[0] * self->above[2];
	head.right[2] = self->faces[0] * self->above[1] - self->faces[1] * self->above[0];
	head.ears = self->ears;
	has_listener = self->heard;
	g_mutex_unlock (&self->lock);
	if (!has_listener)
	{
		g_mutex_unlock (&self->planning);
		return FALSE;
	}
	if (head.ears == LRG_AIR_EARS_BINAURAL)
		find_head (self, &head);
	if (self->stood_when != 0 && distance3 (self->stood, head.position) < FASTEST * (gfloat) (when - self->stood_when) * 1e-6f)
		walked = distance3 (self->stood, head.position);
	memcpy (self->stood, head.position, sizeof self->stood);
	self->stood_when = when;
	{
		const gfloat length = sqrtf (head.right[0] * head.right[0] + head.right[1] * head.right[1] + head.right[2] * head.right[2]);

		for (k = 0; k < 3; k++)
			head.right[k] = length > 1e-6f ? head.right[k] / length : k == 0 ? 1.0f : 0.0f;
	}
	for (i = 0; i < want_slots; i++)
		if (self->slots[i].convolver == NULL)
		{
			AirConvolver *convolver = _lrg_air_convolver_new ((guint) (3.0f * (gfloat) self->rate) / AIR_BLOCK + 2u);

			/* the audio thread looks at it from its next block on */
			g_atomic_pointer_set (&self->slots[i].convolver, convolver);
		}
	self->max_slots = want_slots;
	if (store != self->store)
	{
		/* both count their changes from 1: the same number says nothing */
		for (i = 0; i < MAX_SLOTS; i++)
			self->zones[i].stamp = 0;
		g_set_object (&self->store, store);
	}
	if (snapshot == NULL)
		g_clear_object (&self->paths);
	else
	{
		serial = _lrg_air_snapshot_get_number (snapshot);
		if (self->paths == NULL || lrg_air_paths_get_snapshot (self->paths) != snapshot)
		{
			g_autoptr(LrgAirPaths) old = g_steal_pointer (&self->paths);

			self->paths = lrg_air_paths_new (snapshot);
			new_paths = TRUE;
			/* a door that turns makes a new snapshot every frame */
			if (old != NULL && !new_grid)
				_lrg_air_paths_take_over (self->paths, old);
		}
		if (self->plan_air != NULL)
		{
			LrgAirSample air;
			gfloat       now[3];

			(void) speed_at (self->plan_air, head.position, &air);
			now[0] = CLAMP (air.temperature, 200.0f, 400.0f);
			now[1] = humidity_of (&air);
			now[2] = (gfloat) CLAMP (air.pressure, 1000.0, 1e7);
			if (new_paths || fabsf (now[0] - self->paths_air[0]) > 1.0f || fabsf (now[1] - self->paths_air[1]) > 0.05f
			    || fabsf (now[2] - self->paths_air[2]) > 0.02f * now[2])
			{
				lrg_air_paths_set_air (self->paths, now[0], now[1], now[2]);
				memcpy (self->paths_air, now, sizeof now);
			}
		}
		lrg_air_paths_set_listener (self->paths, head.position, REACH_OF_WAYS);
	}
	stamp = _lrg_air_responses_get_stamp (self->store);

	for (i = 0; i < MAX_SLOTS; i++)
	{
		self->zones[i].users = 0;
		self->zones[i].loudness *= 0.98f;
		if (self->zones[i].loudness < 1e-9f)
			self->zones[i].loudness = 0.0f;
	}
	/* those that have a place in a response keep it; then every room gets one,
	 * the loudest sounds choosing first */
	if (self->paths != NULL)
	{
		g_autofree Wish *wishes = g_new (Wish, self->max_sounds);
		guint            n = 0;
		guint            w;

		for (i = 0; i < self->max_sounds; i++)
		{
			if (sounds[i].state == SOUND_FREE)
				continue;
			wishes[n].sound = i;
			wishes[n].has = sounds[i].slot >= 0;
			wishes[n].room = lrg_air_snapshot_get_room_at (snapshot, sounds[i].at);
			wishes[n++].loudness = MAX (sounds[i].gain * sounds[i].peak, 1e-6f) / MAX (distance3 (sounds[i].at, head.position), 0.5f);
		}
		qsort (wishes, n, sizeof (Wish), by_wish);
		for (w = 0; w < n; w++)
		{
			Sound *sound = &sounds[wishes[w].sound];
			guint  kept = 0;
			guint  j;

			/* rooms further down the list that nothing plays in yet */
			for (i = w + 1u; i < n; i++)
			{
				for (j = 0; j < i && wishes[j].room != wishes[i].room; j++)
					;
				kept += j == i;
			}
			sound->slot = zone_for (self, sound, wishes[w].room, &head, kept);
			if (sound->slot >= 0)
			{
				self->zones[sound->slot].users++;
				self->zones[sound->slot].loudness = MAX (self->zones[sound->slot].loudness, wishes[w].loudness);
			}
		}
	}
	/* a new zone first gets its response, so that the first sound in it has
	 * one; then the stalest of the others */
	for (k = 0; k < (all ? MAX_SLOTS : 2u) && self->paths != NULL; k++)
	{
		gfloat worst = 1.0f;
		gint   which = -1;

		for (i = 0; i < self->max_slots; i++)
		{
			const gfloat stale = staleness (self, &self->zones[i], &head, serial, stamp);

			if (stale >= worst)
			{
				worst = stale;
				which = (gint) i;
			}
		}
		if (which < 0)
			break;
		if (!all && k > 0 && worst < 1000.0f)
		{
			more = TRUE;
			break;
		}
		plan_zone (self, (guint) which, &head);
	}
	/* the direction of what comes first follows the head */
	for (i = 0; i < self->max_slots && self->paths != NULL; i++)
	{
		LrgAirPath path;

		if (self->zones[i].users == 0 || !self->zones[i].ready)
			continue;
		memset (&message, 0, sizeof message);
		message.kind = MESSAGE_SLOT;
		message.at = i;
		if (!lrg_air_paths_find (self->paths, self->zones[i].wanted, &path))
			for (k = 0; k < 3; k++)
				path.toward[k] = (self->zones[i].wanted[k] - head.position[k])
				                 / MAX (distance3 (self->zones[i].wanted, head.position), 0.01f);
		place_around (&head, path.toward, self->rate, &message.first);
		(void) send_message (self, &message);
	}
	for (i = 0; i < self->max_sounds; i++)
	{
		Sound      *sound = &sounds[i];
		const Zone *zone;
		gfloat      late;

		if (sound->state == SOUND_FREE)
			continue;
		find_speed (sound, self->plan_air, &head, sound->started ? (gfloat) (when - sound->when) * 1e-6f : 0.0f);
		find_velocity (sound, when);
		sound->moved += walked;
		if (!sound->started)
		{
			memset (&message, 0, sizeof message);
			message.kind = MESSAGE_START;
			message.at = i;
			message.id = sound->id;
			message.samples = sound->samples;
			message.n = sound->n;
			message.loop = sound->loop;
			message.source = sound->source;
			message.scale = sound->scale;
			message.timed = sound->timed;
			message.begins = sound->begins;
			if (!send_message (self, &message))
			{
				/* the ring is full, nobody renders: give it up */
				g_free (sound->samples);
				g_clear_object (&sound->source);
				g_mutex_lock (&self->lock);
				/* another may have its place since everything was dropped */
				if (self->sounds[i].id == sound->id)
					self->sounds[i].state = SOUND_FREE;
				g_mutex_unlock (&self->lock);
				continue;
			}
			sound->started = TRUE;
		}
		zone = sound->slot >= 0 ? &self->zones[sound->slot] : NULL;
		memset (&message, 0, sizeof message);
		message.kind = MESSAGE_PLAN;
		message.at = i;
		message.id = sound->id;
		late = plan_arrivals (self, sound, &head, zone, &message);
		message.slot = zone != NULL && zone->ready ? sound->slot : -1;
		message.send_gain = sound->gain * power_of (sound);
		late = MAX (late - (zone != NULL ? zone->lead : 0.0f), 0.0f);
		message.send_delay = late * (gfloat) self->rate;
		message.send_jumps = fabsf (late - sound->send_delay) > JUMP + sound->moved / SPEED;
		sound->send_delay = late;
		message.offline = offline;
		message.when = when;
		message.when_frames = when_frames;
		(void) send_message (self, &message);
		if (sound->state == SOUND_ENDING && !sound->stop_sent)
		{
			message.kind = MESSAGE_STOP;
			sound->stop_sent = send_message (self, &message);
		}
		g_mutex_lock (&self->lock);
		if (self->sounds[i].id == sound->id)
		{
			Sound *mine = &self->sounds[i];

			mine->started = sound->started;
			mine->stop_sent = sound->stop_sent;
			memcpy (mine->was, sound->was, sizeof mine->was);
			mine->when = sound->when;
			mine->send_delay = sound->send_delay;
			mine->speed = sound->speed;
			memcpy (mine->velocity, sound->velocity, sizeof mine->velocity);
			memcpy (mine->lengths, sound->lengths, sizeof mine->lengths);
			memcpy (mine->ways, sound->ways, sizeof mine->ways);
			mine->slot = sound->slot;
			mine->quality = zone != NULL ? zone->quality : 0.0f;
			mine->top = zone != NULL ? zone->top : 0.0f;
		}
		g_mutex_unlock (&self->lock);
	}
	g_mutex_unlock (&self->planning);
	return more;
}

static gpointer
planner_main (gpointer data)
{
	LrgAirSound *self = data;
	gboolean     more = FALSE;

	g_mutex_lock (&self->lock);
	while (!self->quit)
	{
		if (!more && self->news == 0)
		{
			g_cond_wait (&self->wake, &self->lock);
			continue;
		}
		self->news = 0;
		if (self->offline)
		{
			more = FALSE;
			continue;
		}
		g_mutex_unlock (&self->lock);
		more = plan (self, FALSE);
		g_mutex_lock (&self->lock);
	}
	g_mutex_unlock (&self->lock);
	return NULL;
}

/* ==========================================================================
 * Solving
 * ========================================================================== */

/* Whether waves could not start from a place with cells of @level: a grille or
 * the edge of a table can fill a cell of half a metre. */
static gboolean
is_hopeless (LrgAirSound *self,
             guint        place,
             guint        level)
{
	const guint what = place * LRG_AIR_N_LEVELS + level;
	guint       i;

	for (i = 0; i < self->hopeless->len; i++)
		if (g_array_index (self->hopeless, guint, i) == what)
			return TRUE;
	return FALSE;
}

/* The run under way cannot be done.  Without a note it would be tried again,
 * and nothing else, for ever. */
static void
give_up_run (LrgAirSound *self)
{
	guint level;
	guint what = _lrg_air_run_get_place (self->run, &level) * LRG_AIR_N_LEVELS;

	what += level;
	g_array_append_val (self->hopeless, what);
	g_clear_pointer (&self->run, _lrg_air_run_free);
}

/* The next run that would help, or NULL.  @ahead: also for places nobody is at
 * yet. */
static AirRun *
next_run (LrgAirSound *self,
          gboolean     ahead)
{
	g_autoptr(LrgAirSnapshot)  snap = NULL;
	g_autoptr(LrgAirResponses) store = NULL;
	gfloat                     listener[3];
	gfloat                     sources[MAX_SLOTS][3];
	guint                      n_sources = 0;
	gfloat                     cell;
	gfloat                     seconds;
	gfloat                     reach;
	gboolean                   offline;
	guint                      level = 0;
	guint                      levels[2];
	guint                      l;
	guint                      i;
	gint                       here;
	guint                      solves_for;

	g_mutex_lock (&self->lock);
	solves_for = self->solves_for;
	self->run_for = solves_for;
	if (self->snapshot == NULL || !self->has_listener || self->live_cell <= 0.0f
	    || (!self->offline && (gdouble) (g_get_monotonic_time () - self->changed) * 1e-6 < REST))
	{
		g_mutex_unlock (&self->lock);
		return NULL;
	}
	snap = lrg_air_snapshot_ref (self->snapshot);
	store = g_object_ref (self->responses);
	memcpy (listener, self->listener, sizeof listener);
	cell = self->live_cell;
	seconds = self->live_seconds;
	reach = self->live_reach;
	offline = self->offline;
	for (i = 0; i < self->max_sounds && n_sources < MAX_SLOTS; i++)
		if (self->sounds[i].state != SOUND_FREE && distance3 (self->sounds[i].at, listener) < reach - 1.0f)
			memcpy (sources[n_sources++], self->sounds[i].at, sizeof sources[0]);
	g_mutex_unlock (&self->lock);

	/* places around, when it has come somewhere new */
	if (!self->has_settled || self->settled_for != solves_for || distance3 (self->settled, listener) > 0.3f * reach
	    || self->settled_serial != _lrg_air_snapshot_get_number (snap))
	{
		(void) lrg_air_responses_add_places (store, snap, listener, reach, 0.0f);
		memcpy (self->settled, listener, sizeof listener);
		self->settled_serial = _lrg_air_snapshot_get_number (snap);
		self->settled_for = solves_for;
		g_array_set_size (self->hopeless, 0);
		self->has_settled = TRUE;
	}
	/* one a little further away stands for it, but not one round a corner */
	here = _lrg_air_responses_find_place (store, snap, listener, 1.5f);
	if (here < 0)
	{
		if (_lrg_air_snapshot_is_solid (snap, listener))
			return NULL;
		here = (gint) lrg_air_responses_add_place (store, listener);
	}
	for (i = 0; i < n_sources; i++)
		if (_lrg_air_responses_find_place (store, snap, sources[i], 1.5f) < 0 && !_lrg_air_snapshot_is_solid (snap, sources[i]))
			(void) lrg_air_responses_add_place (store, sources[i]);

	for (i = 0; i < LRG_AIR_N_LEVELS; i++)
		if (fabsf (log2f (lrg_air_snapshot_get_cell_size (snap, i) / cell)) < fabsf (log2f (lrg_air_snapshot_get_cell_size (snap, level) / cell)))
			level = i;
	/* fast ones first, when that is much faster */
	levels[0] = !offline && level + 1u < LRG_AIR_N_LEVELS && lrg_air_snapshot_get_cell_size (snap, level + 1u) <= 0.51f ? level + 1u : level;
	levels[1] = level;
	for (l = 0; l < 2; l++)
	{
		const gfloat size = lrg_air_snapshot_get_cell_size (snap, levels[l]);
		gint         place = -1;

		if (!is_hopeless (self, (guint) here, levels[l]) && !lrg_air_responses_is_known (store, snap, (guint) here, size))
			place = here;
		/* a place that was added after the run of the listener's */
		for (i = 0; i < n_sources && place < 0; i++)
		{
			const gint at = _lrg_air_responses_find_place (store, snap, sources[i], 1.5f);

			if (at >= 0 && !is_hopeless (self, (guint) at, levels[l]) && !lrg_air_responses_is_known (store, snap, (guint) at, size))
				place = at;
		}
		/* where it may go next */
		if (place < 0 && ahead && l == 1)
		{
			const guint n = lrg_air_responses_get_n_places (store);
			gfloat      least = MIN (0.7f * reach, 9.0f);

			for (i = 0; i < n && (i > 0 || _lrg_air_responses_has_room (store, listener, least)); i++)
			{
				gfloat at[3];
				gfloat far;

				if (!lrg_air_responses_get_place (store, i, at))
					break;
				far = distance3 (at, listener);
				if (far < least && !is_hopeless (self, i, levels[l]) && !lrg_air_responses_is_known (store, snap, i, size))
				{
					least = far;
					place = (gint) i;
				}
			}
		}
		if (place >= 0)
		{
			AirRun *run = _lrg_air_run_prepare (store, snap, levels[l], (guint) place, seconds, reach, NULL);

			if (run != NULL)
				_lrg_air_run_set_live (run);
			return run;
		}
	}
	return NULL;
}

/* Whether the run under way is still for what was asked for last. */
static gboolean
is_wanted (LrgAirSound *self)
{
	gboolean wanted;

	g_mutex_lock (&self->lock);
	wanted = self->run_for == self->solves_for;
	g_mutex_unlock (&self->lock);
	return wanted;
}

/* What the solver thread does in one go; returns FALSE when it can rest.  With
 * the graphics card the waves themselves run in lrg_air_sound_update(). */
static gboolean
solve (LrgAirSound *self,
       gboolean     gpu)
{
	if (self->run != NULL && !is_wanted (self))
	{
		/* what is on the graphics card is let go where it was made */
		if (self->run_on_gpu && !_lrg_air_run_is_recorded (self->run))
			return FALSE;
		g_clear_pointer (&self->run, _lrg_air_run_free);
	}
	if (self->run == NULL)
	{
		self->run = next_run (self, TRUE);
		self->run_begun = self->run_on_gpu = self->run_started = FALSE;
		return self->run != NULL;
	}
	if (_lrg_air_run_is_recorded (self->run))
	{
		if (_lrg_air_run_finish (self->run))
			g_clear_pointer (&self->run, _lrg_air_run_free);
		else
			give_up_run (self);
		return TRUE;
	}
	if (!self->run_begun)
	{
		self->run_begun = TRUE;
		if (!_lrg_air_run_begin (self->run, MAX (g_get_num_processors () / 4u, 1u), NULL))
			give_up_run (self);
		return TRUE;
	}
	/* the rest is the caller's of lrg_air_sound_update() */
	if (gpu)
		return FALSE;
	if (!self->run_started)
	{
		if (!_lrg_air_run_start (self->run, LRG_AIR_BACKEND_CPU, NULL, NULL, &self->run_started, NULL))
			give_up_run (self);
		return TRUE;
	}
	(void) _lrg_air_run_step (self->run, 32, TRUE);
	return TRUE;
}

static gpointer
solver_main (gpointer data)
{
	LrgAirSound *self = data;

	g_mutex_lock (&self->lock);
	while (!self->quit)
	{
		const gboolean gpu = self->compute != NULL;
		gboolean       more;

		if (self->offline || self->live_cell <= 0.0f)
		{
			g_cond_wait (&self->wake_solver, &self->lock);
			continue;
		}
		g_mutex_unlock (&self->lock);
		g_mutex_lock (&self->solving);
		more = solve (self, gpu);
		g_mutex_unlock (&self->solving);
		g_mutex_lock (&self->lock);
		/* nothing to do: look again now and then */
		if (!more && !self->quit)
			g_cond_wait_until (&self->wake_solver, &self->lock, g_get_monotonic_time () + (gpu ? 8000 : 100000));
	}
	g_mutex_unlock (&self->lock);
	return NULL;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_air_sound_dispose (GObject *object)
{
	LrgAirSound *self = LRG_AIR_SOUND (object);

	if (self->planner != NULL)
	{
		g_mutex_lock (&self->lock);
		self->quit = TRUE;
		g_cond_broadcast (&self->wake);
		g_cond_broadcast (&self->wake_solver);
		g_mutex_unlock (&self->lock);
		g_thread_join (g_steal_pointer (&self->planner));
		g_thread_join (g_steal_pointer (&self->solver));
	}
	g_clear_pointer (&self->run, _lrg_air_run_free);
	G_OBJECT_CLASS (lrg_air_sound_parent_class)->dispose (object);
}

static void
lrg_air_sound_finalize (GObject *object)
{
	LrgAirSound *self = LRG_AIR_SOUND (object);
	guint        i;

	/* nobody renders any more: take over what is on the way */
	while (self->ring_out != self->ring_in)
	{
		const Message *message = &self->ring[(guint) self->ring_out % RING];

		if (message->kind == MESSAGE_START)
		{
			LrgAudioSource *source = message->source;

			g_free (message->samples);
			g_clear_object (&source);
		}
		else if (message->kind == MESSAGE_RESPONSE)
			_lrg_air_filter_free (message->filter);
		self->ring_out++;
	}
	collect (self);
	for (i = 0; i < self->max_sounds; i++)
	{
		g_free (self->voices[i].samples);
		g_clear_object (&self->voices[i].source);
		g_free (self->voices[i].line);
		g_free (self->sounds[i].samples);
		g_clear_object (&self->sounds[i].source);
	}
	for (i = 0; i < MAX_SLOTS; i++)
	{
		Slot *slot = &self->slots[i];

		_lrg_air_filter_free (slot->waiting);
		if (slot->convolver == NULL)
			continue;
		_lrg_air_filter_free (_lrg_air_convolver_steal (slot->convolver));
		_lrg_air_convolver_forget (slot->convolver);
		_lrg_air_convolver_free (slot->convolver);
	}
	g_clear_object (&self->binaural);
	g_clear_object (&self->head);
	g_free (self->head_name);
	g_aligned_free (self->voices);
	g_free (self->slots);
	g_free (self->sinc);
	g_free (self->sounds);
	g_free (self->ring);
	g_free (self->gone);
	g_clear_object (&self->paths);
	g_clear_object (&self->store);
	g_array_unref (self->hopeless);
	_lrg_air_wave_programs_free (self->programs);
	g_clear_object (&self->grid);
	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_clear_pointer (&self->air, lrg_air_state_unref);
	g_clear_pointer (&self->plan_air, lrg_air_state_unref);
	g_clear_object (&self->responses);
	g_clear_object (&self->compute);
	if (self->ear_destroy != NULL)
		self->ear_destroy (self->ear_data);
	g_mutex_clear (&self->lock);
	g_mutex_clear (&self->planning);
	g_mutex_clear (&self->solving);
	g_cond_clear (&self->wake);
	g_cond_clear (&self->wake_solver);
	G_OBJECT_CLASS (lrg_air_sound_parent_class)->finalize (object);
}

static void
lrg_air_sound_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgAirSound *self = LRG_AIR_SOUND (object);

	switch (prop_id)
	{
	case PROP_RATE:        g_value_set_uint (value, self->rate); break;
	case PROP_MAX_SOURCES: g_value_set_uint (value, self->max_sounds); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_sound_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	LrgAirSound *self = LRG_AIR_SOUND (object);

	switch (prop_id)
	{
	case PROP_RATE:        self->rate = g_value_get_uint (value); break;
	case PROP_MAX_SOURCES: self->max_sounds = g_value_get_uint (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void lrg_air_sound_constructed (GObject *object);

static void
lrg_air_sound_class_init (LrgAirSoundClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags once = G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS;

	object_class->constructed = lrg_air_sound_constructed;
	object_class->dispose = lrg_air_sound_dispose;
	object_class->finalize = lrg_air_sound_finalize;
	object_class->get_property = lrg_air_sound_get_property;
	object_class->set_property = lrg_air_sound_set_property;

	/**
	 * LrgAirSound:rate:
	 *
	 * Samples a second it works with.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RATE] = g_param_spec_uint ("rate", NULL, "Samples a second", 8000, 192000, 48000, once);

	/**
	 * LrgAirSound:max-sources:
	 *
	 * Sounds it plays at a time.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MAX_SOURCES] = g_param_spec_uint ("max-sources", NULL, "Sounds at a time", 1, MAX_SOUNDS, 32, once);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_sound_init (LrgAirSound *self)
{
	g_mutex_init (&self->lock);
	g_mutex_init (&self->planning);
	g_mutex_init (&self->solving);
	g_cond_init (&self->wake);
	g_cond_init (&self->wake_solver);
	self->hopeless = g_array_new (FALSE, FALSE, sizeof (guint));
	self->next_id = 1;
	self->forward[2] = -1.0f;
	self->up[1] = 1.0f;
	self->when = 1;
	self->max_slots = self->want_slots = 8;
	self->max_own = 16;
	self->live_cell = 0.25f;
	self->live_seconds = 0.5f;
	self->live_reach = 12.0f;
	self->full_scale = 20.0f;
}

/* What the rate and the number of sounds decide: also for one that a binding
 * made with g_object_new(). */
static void
lrg_air_sound_constructed (GObject *object)
{
	LrgAirSound *self = LRG_AIR_SOUND (object);
	const guint  rate = self->rate;
	guint        p;
	guint        i;
	gint         k;

	G_OBJECT_CLASS (lrg_air_sound_parent_class)->constructed (object);
	self->behind = 0.035f * (gfloat) rate;
	/* the way it can be late: 230 m */
	(void) sinc_table ();
	self->line_size = 1024;
	while (self->line_size < (guint) (0.67f * (gfloat) rate))
		self->line_size *= 2u;
	self->sounds = g_new0 (Sound, self->max_sounds);
	self->slots = g_new0 (Slot, MAX_SLOTS);
	self->sinc = g_malloc (sizeof (gfloat) * TAPS * (PHASES + 1));
	self->voices = g_aligned_alloc0 (self->max_sounds, sizeof (Voice), 32);
	for (i = 0; i < self->max_sounds; i++)
	{
		self->voices[i].line = g_new0 (gfloat, self->line_size + TAPS);
		self->sounds[i].slot = -1;
	}
	self->ring = g_new0 (Message, RING);
	self->gone = g_new0 (Gone, RING);
	self->responses = lrg_air_responses_new ();
	for (i = 0; i < MAX_SLOTS; i++)
		self->slots[i].convolver = i < self->max_slots ? _lrg_air_convolver_new ((guint) (3.0f * (gfloat) rate) / AIR_BLOCK + 2u) : NULL;
	for (p = 0; p <= PHASES; p++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < TAPS; k++)
		{
			const gdouble d = (gdouble) p / PHASES + TAPS / 2 - 1 - k;
			const gdouble w = d / (TAPS / 2);
			const gdouble v = (fabs (d) < 1e-9 ? 1.0 : sin (G_PI * d) / (G_PI * d))
			                  * (fabs (w) < 1.0 ? 0.5 + 0.5 * cos (G_PI * w) : 0.0);

			self->sinc[p][k] = (gfloat) v;
			sum += v;
		}
		for (k = 0; k < TAPS; k++)
			self->sinc[p][k] = (gfloat) (self->sinc[p][k] / sum);
	}
	self->planner = g_thread_new ("air planner", planner_main, self);
	self->solver = g_thread_new ("air solver", solver_main, self);
}

LrgAirSound *
lrg_air_sound_new (guint rate,
                   guint max_sources)
{
	g_return_val_if_fail (rate >= 8000 && rate <= 192000, NULL);

	return g_object_new (LRG_TYPE_AIR_SOUND, "rate", rate, "max-sources", max_sources == 0 ? 32u : MIN (max_sources, MAX_SOUNDS), NULL);
}

void
lrg_air_sound_set_grid (LrgAirSound *self,
                        LrgAirGrid  *grid)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_return_if_fail (grid == NULL || LRG_IS_AIR_GRID (grid));

	g_mutex_lock (&self->lock);
	g_set_object (&self->grid, grid);
	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	self->new_grid = TRUE;
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_responses (LrgAirSound     *self,
                             LrgAirResponses *responses)
{
	LrgAirResponses *next;
	LrgAirResponses *old;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_return_if_fail (responses == NULL || LRG_IS_AIR_RESPONSES (responses));

	next = responses != NULL ? g_object_ref (responses) : lrg_air_responses_new ();
	g_mutex_lock (&self->lock);
	old = self->responses;
	self->responses = next;
	self->solves_for++;
	g_mutex_unlock (&self->lock);
	g_object_unref (old);
}

LrgAirResponses *
lrg_air_sound_get_responses (LrgAirSound *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), NULL);
	return self->responses;
}

void
lrg_air_sound_set_live (LrgAirSound   *self,
                        gfloat         cell,
                        gfloat         seconds,
                        gfloat         reach,
                        LrgGpuCompute *compute)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_return_if_fail (compute == NULL || LRG_IS_GPU_COMPUTE (compute));

	g_mutex_lock (&self->lock);
	self->live_cell = cell > 0.0f ? MIN (cell, 1000.0f) : 0.0f;
	self->live_seconds = seconds > 0.05f ? MIN (seconds, 10.0f) : 0.05f;
	self->live_reach = reach > 3.0f ? MIN (reach, 1000.0f) : 3.0f;
	g_set_object (&self->compute, compute);
	/* the run under way is dropped by whoever is at it */
	self->solves_for++;
	g_cond_broadcast (&self->wake_solver);
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_offline (LrgAirSound *self,
                           gboolean     offline)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_mutex_lock (&self->lock);
	if (self->offline != offline)
		self->following = FALSE;
	self->offline = offline;
	g_cond_broadcast (&self->wake_solver);
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_max_responses (LrgAirSound *self,
                                 guint        n)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	/* with the next round: a frame does not wait for the planner */
	g_mutex_lock (&self->lock);
	self->want_slots = CLAMP (n, 1u, MAX_SLOTS);
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_listener (LrgAirSound  *self,
                            const gfloat *position,
                            const gfloat *forward,
                            const gfloat *up)
{
	static const gfloat ahead[3] = { 0.0f, 0.0f, -1.0f };
	static const gfloat above[3] = { 0.0f, 1.0f, 0.0f };

	g_return_if_fail (LRG_IS_AIR_SOUND (self) && position != NULL);

	if (!is_place (position))
		return;
	g_mutex_lock (&self->lock);
	memcpy (self->listener, position, sizeof self->listener);
	memcpy (self->forward, forward != NULL && is_place (forward) ? forward : ahead, sizeof self->forward);
	memcpy (self->up, up != NULL && is_place (up) ? up : above, sizeof self->up);
	self->has_listener = TRUE;
	/* a turn of the head counts from the next block on, without the planner */
	if (self->binaural != NULL)
		lrg_binaural_turn (self->binaural, self->forward, self->up);
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_ears (LrgAirSound *self,
                        LrgAirEars   ears)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_mutex_lock (&self->lock);
	self->ears = ears;
	g_mutex_unlock (&self->lock);
}

LrgAirEars
lrg_air_sound_get_ears (LrgAirSound *self)
{
	LrgAirEars ears;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), LRG_AIR_EARS_HEADPHONES);
	g_mutex_lock (&self->lock);
	ears = self->ears;
	g_mutex_unlock (&self->lock);
	return ears;
}

void
lrg_air_sound_set_head (LrgAirSound *self,
                        LrgHrtf     *head)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_return_if_fail (head == NULL || LRG_IS_HRTF (head));

	g_mutex_lock (&self->lock);
	if (g_set_object (&self->head, head) || self->head_name != NULL)
		self->new_head = TRUE;
	g_clear_pointer (&self->head_name, g_free);
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_head_name (LrgAirSound *self,
                             const gchar *name)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	if (name != NULL && *name == '\0')
		name = NULL;
	g_mutex_lock (&self->lock);
	if (self->head != NULL || g_strcmp0 (self->head_name, name) != 0)
		self->new_head = TRUE;
	g_clear_object (&self->head);
	g_free (self->head_name);
	self->head_name = g_strdup (name);
	g_mutex_unlock (&self->lock);
}

LrgHrtf *
lrg_air_sound_get_head (LrgAirSound *self)
{
	LrgHrtf *head = NULL;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), NULL);
	g_mutex_lock (&self->lock);
	if (self->head != NULL)
		head = g_object_ref (self->head);
	g_mutex_unlock (&self->lock);
	return head;
}

void
lrg_air_sound_set_max_filters (LrgAirSound *self,
                               guint        n)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_atomic_int_set (&self->max_own, (gint) MIN (n, MOST_OWN));
}

void
lrg_air_sound_set_full_scale (LrgAirSound *self,
                              gfloat       decibels)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	self->full_scale = 20e-6f * powf (10.0f, 0.05f * (decibels > 40.0f ? MIN (decibels, 200.0f) : 40.0f));
}

void
lrg_air_sound_set_immersion (LrgAirSound  *self,
                             gfloat        share,
                             const gfloat *gains)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	_lrg_air_immersion_set (&self->immersion, share, gains);
}

void
lrg_air_sound_set_ear_func (LrgAirSound    *self,
                            LrgAirEarFunc   func,
                            gpointer        user_data,
                            GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	if (self->ear_destroy != NULL)
		self->ear_destroy (self->ear_data);
	self->ear_data = user_data;
	self->ear_destroy = destroy;
	self->ear = func;
}

/* ==========================================================================
 * Sounds
 * ========================================================================== */

/* Where a pulse goes, and when it begins.  With the lock. */
static void
describe_pulse (LrgAirSound *self,
                Sound       *sound,
                LrgAirPulse *pulse)
{
	guint b;
	guint a;

	if (lrg_air_pulse_get_direction (pulse, sound->forward))
	{
		sound->directed = TRUE;
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			for (a = 0; a < LRG_AIR_N_ANGLES; a++)
				sound->directivity[b][a] = 20.0f * log10f (MAX (lrg_air_pulse_get_gain (pulse, (gfloat) a * (gfloat) G_PI / 6.0f, b), 1e-3f));
	}
	/* it was measured on the ground, which gives half of it: in a place the
	 * ground is there and does that itself */
	if (self->grid != NULL && lrg_air_pulse_get_grounded (pulse))
		sound->gain = 0.5f;
	if (self->following)
	{
		sound->timed = TRUE;
		sound->begins = (guint) (gint64) floor ((lrg_air_pulse_get_time (pulse) + self->offset_of_level) * self->rate + 0.5);
	}
}

static guint
add_sound (LrgAirSound    *self,
           gfloat         *samples,
           gsize           n,
           gboolean        loop,
           LrgAudioSource *source,
           gfloat          scale,
           gfloat          peak,
           const gfloat   *position,
           LrgAirPulse    *pulse)
{
	guint id = 0;
	guint i;

	g_mutex_lock (&self->lock);
	for (i = 0; !self->off && i < self->max_sounds && is_place (position) && isfinite (scale); i++)
	{
		Sound *sound = &self->sounds[i];

		if (sound->state != SOUND_FREE)
			continue;
		memset (sound, 0, sizeof *sound);
		sound->state = SOUND_NEW;
		sound->id = id = self->next_id;
		self->next_id = MAX (self->next_id + 1u, 1u);
		memcpy (sound->at, position, sizeof sound->at);
		memcpy (sound->seen, position, sizeof sound->seen);
		sound->forward[2] = -1.0f;
		sound->gain = 1.0f;
		sound->peak = peak;
		sound->samples = samples;
		sound->n = n;
		sound->loop = loop;
		sound->source = source;
		sound->scale = scale;
		sound->slot = -1;
		if (pulse != NULL)
			describe_pulse (self, sound, pulse);
		break;
	}
	g_mutex_unlock (&self->lock);
	if (id == 0)
	{
		g_free (samples);
		g_clear_object (&source);
	}
	return id;
}

guint
lrg_air_sound_play (LrgAirSound  *self,
                    const gfloat *pascal,
                    gsize         n,
                    gboolean      loop,
                    const gfloat *position)
{
	gfloat peak = 0.0f;
	gsize  i;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self) && pascal != NULL && n > 0 && position != NULL, 0);

	for (i = 0; i < n; i++)
		if (fabsf (pascal[i]) < LOUDEST)
			peak = MAX (peak, fabsf (pascal[i]));
	return add_sound (self, g_memdup2 (pascal, n * sizeof (gfloat)), n, loop, NULL, 1.0f, peak, position, NULL);
}

guint
lrg_air_sound_play_pulse (LrgAirSound *self,
                          LrgAirPulse *pulse)
{
	const gfloat *samples;
	gfloat        at[3];
	gfloat        peak = 0.0f;
	guint         n;
	guint         i;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self) && pulse != NULL, 0);
	g_return_val_if_fail (self->rate == LRG_AIR_PULSE_RATE, 0);

	samples = lrg_air_pulse_get_samples (pulse, &n);
	for (i = 0; i < n; i++)
		peak = MAX (peak, fabsf (samples[i]));
	if (peak <= 0.0f)
		return 0;
	lrg_air_pulse_get_position (pulse, at);
	return add_sound (self, g_memdup2 (samples, n * sizeof (gfloat)), n, FALSE, NULL, 1.0f, peak, at, pulse);
}

void
lrg_air_sound_follow (LrgAirSound *self,
                      gdouble      time)
{
	gdouble want;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	/* 30 years */
	if (!(fabs (time) < 1e9))
		return;
	g_mutex_lock (&self->lock);
	/* a block is begun already, also offline */
	want = (gdouble) (guint) g_atomic_int_get (&self->handed) / self->rate + (self->offline ? (gdouble) AIR_BLOCK / self->rate : MARGIN) - time;
	if (!self->following || fabs (want - self->offset_of_level) > DRIFT)
		self->offset_of_level = want;
	else if (!self->offline)
		self->offset_of_level += (want - self->offset_of_level) * 0.005;
	self->following = TRUE;
	g_mutex_unlock (&self->lock);
}

gboolean
_lrg_air_sound_is_offline (LrgAirSound *self)
{
	gboolean offline;

	g_mutex_lock (&self->lock);
	offline = self->offline;
	g_mutex_unlock (&self->lock);
	return offline;
}

void
_lrg_air_sound_set_on (LrgAirSound *self,
                       gboolean     on)
{
	guint i;

	g_mutex_lock (&self->lock);
	self->off = !on;
	for (i = 0; !on && i < self->max_sounds; i++)
	{
		/* those the audio thread has are gone for everybody else: it hears of
		 * it before of what takes their places */
		end_sound (&self->sounds[i]);
		self->sounds[i].state = SOUND_FREE;
		self->sounds[i].slot = -1;
	}
	if (!on)
	{
		self->hush = TRUE;
		g_atomic_int_set (&self->cut, 1);
		g_atomic_int_set (&self->ends, 0);
	}
	g_mutex_unlock (&self->lock);
}

guint
_lrg_air_sound_get_handed (LrgAirSound *self)
{
	return (guint) g_atomic_int_get (&self->handed);
}

gboolean
_lrg_air_sound_is_following (LrgAirSound *self)
{
	gboolean following;

	g_mutex_lock (&self->lock);
	following = self->following;
	g_mutex_unlock (&self->lock);
	return following;
}

void
lrg_air_sound_set_state (LrgAirSound *self,
                         LrgAirState *state)
{
	LrgAirState *old;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	g_mutex_lock (&self->lock);
	old = self->air;
	self->air = state != NULL ? lrg_air_state_ref (state) : NULL;
	g_mutex_unlock (&self->lock);
	g_clear_pointer (&old, lrg_air_state_unref);
}

guint
lrg_air_sound_play_wave (LrgAirSound  *self,
                         LrgWaveData  *wave,
                         gfloat        decibels,
                         gboolean      loop,
                         const gfloat *position)
{
	g_autoptr(LrgWaveData) copy = NULL;
	g_autofree gfloat     *samples = NULL;
	gsize                  n = 0;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self) && LRG_IS_WAVE_DATA (wave) && position != NULL, 0);

	copy = lrg_wave_data_convert (wave, self->rate, 32, 1);
	if (copy == NULL)
		return 0;
	samples = lrg_wave_data_get_samples (copy, &n);
	if (samples == NULL || n == 0)
		return 0;
	return add_sound (self, g_steal_pointer (&samples), n, loop, NULL, 20e-6f * powf (10.0f, 0.05f * decibels),
	                  20e-6f * powf (10.0f, 0.05f * decibels), position, NULL);
}

guint
lrg_air_sound_play_source (LrgAirSound    *self,
                           LrgAudioSource *source,
                           gfloat          decibels,
                           const gfloat   *position)
{
	const gfloat scale = 20e-6f * powf (10.0f, 0.05f * decibels);

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self) && LRG_IS_AUDIO_SOURCE (source) && position != NULL, 0);
	g_return_val_if_fail ((gpointer) source != (gpointer) self, 0);
	return add_sound (self, NULL, 0, FALSE, g_object_ref (source), scale, scale, position, NULL);
}

/* With the lock. */
static Sound *
find_sound (LrgAirSound *self,
            guint        id)
{
	guint i;

	for (i = 0; i < self->max_sounds; i++)
		if (self->sounds[i].state != SOUND_FREE && self->sounds[i].id == id)
			return &self->sounds[i];
	return NULL;
}

void
lrg_air_sound_move (LrgAirSound  *self,
                    guint         id,
                    const gfloat *position,
                    const gfloat *forward)
{
	Sound *sound;

	g_return_if_fail (LRG_IS_AIR_SOUND (self) && position != NULL);

	g_mutex_lock (&self->lock);
	sound = find_sound (self, id);
	if (sound != NULL && is_place (position))
	{
		memcpy (sound->at, position, sizeof sound->at);
		if (forward != NULL && is_place (forward))
		{
			const gfloat length = sqrtf (forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
			guint        k;

			for (k = 0; k < 3 && length > 0.0f; k++)
				sound->forward[k] = forward[k] / length;
		}
	}
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_gain (LrgAirSound *self,
                        guint        id,
                        gfloat       gain)
{
	Sound *sound;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_mutex_lock (&self->lock);
	sound = find_sound (self, id);
	if (sound != NULL)
		sound->gain = gain > 0.0f ? MIN (gain, 1e6f) : 0.0f;
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_set_directivity (LrgAirSound  *self,
                               guint         id,
                               const gfloat *decibels)
{
	Sound *sound;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_mutex_lock (&self->lock);
	sound = find_sound (self, id);
	if (sound != NULL)
	{
		guint i;

		sound->directed = decibels != NULL;
		for (i = 0; decibels != NULL && i < LRG_AIR_N_BANDS * LRG_AIR_N_ANGLES; i++)
			sound->directivity[i / LRG_AIR_N_ANGLES][i % LRG_AIR_N_ANGLES] = isfinite (decibels[i]) ? CLAMP (decibels[i], -200.0f, 60.0f)
			                                                                : -200.0f;
	}
	g_mutex_unlock (&self->lock);
}

void
lrg_air_sound_stop (LrgAirSound *self,
                    guint        id)
{
	Sound *sound;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));
	g_mutex_lock (&self->lock);
	sound = find_sound (self, id);
	if (sound != NULL)
		end_sound (sound);
	g_mutex_unlock (&self->lock);
}

gboolean
lrg_air_sound_is_playing (LrgAirSound *self,
                          guint        id)
{
	gboolean playing;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), FALSE);
	g_mutex_lock (&self->lock);
	playing = find_sound (self, id) != NULL;
	g_mutex_unlock (&self->lock);
	return playing;
}

guint
lrg_air_sound_get_n_playing (LrgAirSound *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), 0);
	g_mutex_lock (&self->lock);
	for (i = 0; i < self->max_sounds; i++)
		n += self->sounds[i].state != SOUND_FREE;
	g_mutex_unlock (&self->lock);
	return n;
}

gfloat
lrg_air_sound_get_quality (LrgAirSound *self,
                           guint        id,
                           gfloat      *out_top)
{
	const Sound *sound;
	gfloat       quality = 0.0f;
	gfloat       top = 0.0f;

	g_return_val_if_fail (LRG_IS_AIR_SOUND (self), 0.0f);
	g_mutex_lock (&self->lock);
	sound = find_sound (self, id);
	if (sound != NULL)
	{
		quality = sound->quality;
		top = sound->top;
	}
	g_mutex_unlock (&self->lock);
	if (out_top != NULL)
		*out_top = top;
	return quality;
}

void
lrg_air_sound_update (LrgAirSound *self)
{
	g_autoptr(LrgGpuCompute) compute = NULL;
	gboolean                 offline;
	gboolean                 gpu;
	gboolean                 fine;
	guint                    tries;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	g_mutex_lock (&self->lock);
	if (self->grid != NULL)
	{
		LrgAirSnapshot *snapshot = lrg_air_grid_ref_snapshot (self->grid);

		/* one that is not made yet is not a place without walls */
		if (snapshot != self->snapshot && lrg_air_snapshot_get_serial (snapshot) > 0)
		{
			g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
			self->snapshot = lrg_air_snapshot_ref (snapshot);
			self->changed = g_get_monotonic_time ();
		}
		lrg_air_snapshot_unref (snapshot);
	}
	offline = self->offline;
	{
		const guint handed = (guint) g_atomic_int_get (&self->handed);
		guint       i;

		/* everything as it is at this moment */
		if (offline)
			self->when += (gint64) (gint) (handed - self->when_frames) * 1000000 / (gint64) self->rate;
		else
			self->when = g_get_monotonic_time ();
		self->when_frames = handed;
		for (i = 0; i < self->max_sounds; i++)
			memcpy (self->sounds[i].seen, self->sounds[i].at, sizeof self->sounds[i].seen);
		memcpy (self->heard_at, self->listener, sizeof self->heard_at);
		memcpy (self->faces, self->forward, sizeof self->faces);
		memcpy (self->above, self->up, sizeof self->above);
		self->heard = self->has_listener;
	}
	/* a window that was closed takes its graphics card along: then the
	 * processor does it */
	if (self->compute != NULL && !lrg_gpu_compute_make_current (self->compute))
	{
		g_clear_object (&self->compute);
		self->solves_for++;
	}
	gpu = self->compute != NULL;
	if (gpu)
		compute = g_object_ref (self->compute);
	self->news++;
	g_cond_signal (&self->wake);
	g_mutex_unlock (&self->lock);

	if (offline)
	{
		/* what is not known is worked out now, but nothing ahead */
		g_mutex_lock (&self->solving);
		if (!is_wanted (self))
			g_clear_pointer (&self->run, _lrg_air_run_free);
		/* a store that is allowed no memory forgets the first run for the
		 * second: it must not go round and round */
		for (tries = 0; tries < 2u * MAX_SLOTS + 4u; tries++)
		{
			if (self->run == NULL)
			{
				self->run = next_run (self, FALSE);
				self->run_begun = self->run_on_gpu = self->run_started = FALSE;
			}
			if (self->run == NULL)
				break;
			fine = self->run_begun || _lrg_air_run_begin (self->run, 0, NULL);
			while (fine && !self->run_started)
				fine = _lrg_air_run_start (self->run, gpu ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU, compute, NULL, &self->run_started, NULL);
			if (!fine)
			{
				give_up_run (self);
				continue;
			}
			while (!_lrg_air_run_step (self->run, 256, TRUE))
				;
			if (_lrg_air_run_finish (self->run))
				g_clear_pointer (&self->run, _lrg_air_run_free);
			else
				give_up_run (self);
		}
		g_mutex_unlock (&self->solving);
		(void) plan (self, TRUE);
	}
	else if ((gpu || self->had_gpu) && g_mutex_trylock (&self->solving))
	{
		/* what the solver may not drop */
		if (self->run != NULL && self->run_on_gpu && !is_wanted (self))
			g_clear_pointer (&self->run, _lrg_air_run_free);
		if (self->programs_of != compute)
		{
			g_clear_pointer (&self->programs, _lrg_air_wave_programs_free);
			self->programs_of = compute;
		}
		if (self->run == NULL || !gpu || !self->run_begun)
			;
		else if (self->programs == NULL)
		{
			/* once, and in a frame of its own */
			self->programs = _lrg_air_wave_programs_new (compute, NULL);
			self->had_gpu = TRUE;
			if (self->programs == NULL)
			{
				/* it cannot do it: the processor can */
				g_mutex_lock (&self->lock);
				if (self->compute == compute)
					g_clear_object (&self->compute);
				self->solves_for++;
				g_mutex_unlock (&self->lock);
			}
		}
		else if (!self->run_started)
		{
			self->run_on_gpu = TRUE;
			if (!_lrg_air_run_start (self->run, LRG_AIR_BACKEND_GPU, compute, self->programs, &self->run_started, NULL))
				give_up_run (self);
		}
		else if (self->run_on_gpu && !_lrg_air_run_is_recorded (self->run))
			(void) _lrg_air_run_step (self->run, 24, FALSE);
		g_mutex_unlock (&self->solving);
	}
}

void
lrg_air_sound_get_load (LrgAirSound *self,
                        gdouble     *out_mean,
                        gdouble     *out_worst)
{
	gint n;
	gint sum;
	gint worst;

	g_return_if_fail (LRG_IS_AIR_SOUND (self));

	n = g_atomic_int_get (&self->load_n);
	sum = g_atomic_int_get (&self->load_sum);
	worst = g_atomic_int_get (&self->load_worst);
	g_atomic_int_add (&self->load_n, -n);
	g_atomic_int_add (&self->load_sum, -sum);
	g_atomic_int_set (&self->load_worst, 0);
	if (out_mean != NULL)
		*out_mean = n > 0 ? 0.1 * sum / n : 0.0;
	if (out_worst != NULL)
		*out_worst = 0.1 * worst;
}
