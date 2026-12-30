/* lrg-combustion-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How loud an exhaust and an engine are comes from TM 5-805-4 (US Army, "Noise and
 * Vibration Control", appendix C, equations C-6 to C-8), what they sound like from
 * their parts: a pulse for each cylinder at the angle its valve opens, a pipe that is
 * open at one end and all but shut at the other, things that ring when they are hit.
 *
 * The game's thread writes numbers with g_atomic_int_set(), and the audio thread reads
 * them at the beginning of each block of its own.  An engine is many numbers: the audio
 * thread takes them over when it has faded out, and once more should they have changed
 * meanwhile (@revision).
 */

#include "config.h"

#include <string.h>

#include "lrg-combustion-sound.h"
#include "lrg-vehicle-sound-private.h"

#define MOST        LRG_COMBUSTION_SOUND_CYLINDERS
#define QUIETEST    1e-7f        /* Pa, far under what one hears */
#define HALF_SPACE  8.0f         /* dB from power to pressure 1 m away over the ground */
#define HORSEPOWER  1341.0f      /* in a MW */
#define GAS_SPEED   500.0f       /* m/s of sound in exhaust gas of some 350 degrees */
#define LONGEST     12.0f        /* m */
#define SECOND_PIPE 1.06f        /* the second pipe is a little longer */
#define SECOND_GAIN 0.65f        /* and farther from who listens */
#define END         0.85f        /* that an open end throws back of a slow wave */
#define ROUND       0.75f        /* that is left after both ends */
#define SWALLOWED   0.80f        /* of either by the best silencer */
#define LOUDNESS    2.4f         /* measured: brings the pulses to the rule after their pipe */
#define SILENCER    35.0f        /* dB of the best */
#define BONNET      12.0f        /* dB between an engine and who stands beside the car */
#define AIRBOX      15.0f        /* dB more of a filter and its box */
#define SMOOTH      0.02f        /* s */

/* angles as shares of the two turns of a cycle, from the firing */
#define OPENS       (130.0f / 720.0f)        /* the exhaust valve */
#define BREATHES    (360.0f / 720.0f)
#define BLOWDOWN    (180.0f / 720.0f)
#define PUSHED_OUT  (230.0f / 720.0f)
#define SHUTS_OUT   (375.0f / 720.0f)
#define SHUTS_IN    (590.0f / 720.0f)

enum
{
	PART_EXHAUST,
	PART_CRACK,
	PART_INTAKE,
	PART_VALVES,
	PART_KNOCK,
	PART_WHISTLE,
	PART_RUSH,
	PART_STARTER,
	N_PARTS
};

/* What the engine is and does, as one reads it. */
typedef struct
{
	guint    cylinders;
	gfloat   displacement;
	gboolean diesel;
	gfloat   length;
	gfloat   silencer;
	gfloat   boost;
	gfloat   turbine;        /* turns a minute */
	gfloat   rpm;
	gfloat   load;
	gboolean running;
} Now;

/* An exhaust pipe. */
typedef struct
{
	gfloat *line;            /* what went in, the newest at @at */
	gfloat  back;            /* low passes at its ends */
	gfloat  end;
	gfloat  burst;           /* of what burns in it */
} Pipe;

struct _LrgCombustionSound
{
	GObject   parent_instance;

	guint     rate;
	guint32   seed;

	/* set by the game, read by the audio thread */
	gint      revision;                /* of the engine */
	gint      cylinders;
	gint      displacement;
	gint      diesel;
	gint      firing[MOST];            /* in cycles */
	gint      bank[MOST];
	gint      exhaust_scale;           /* what makes a mean square of 1 of the pulses */
	gint      intake_scale;
	gint      length;
	gint      silencer;
	gint      boost;
	gint      turbine;
	gint      rpm;
	gint      load;
	gint      running;
	gint      restart;

	/* the audio thread's */
	gfloat    block[SOUND_BLOCK];
	guint     left;                    /* of the block */
	gint      known;                   /* the revision that is played */
	guint     n;
	gfloat    at[MOST];
	guint8    to[MOST];
	gfloat    scale[2];                /* exhaust, intake */
	gfloat    fade;
	gfloat    now[N_PARTS];
	gfloat    speed;                   /* turns a second */
	gfloat    phase;                   /* in cycles */
	gfloat    reach;                   /* of the pipe, in samples */
	gfloat    wander;                  /* of an idling engine */
	gfloat    strength[MOST];          /* of the pulse under way */
	gfloat    habit[MOST];             /* no two cylinders are the same */
	guint32   random;
	guint     quiet;                   /* samples */
	Pipe      pipe[2];
	gfloat   *lines;
	guint     mask;
	guint     head;
	gfloat    muffle[2];
	gfloat    slow;                    /* for the DC blocker */
	gfloat    breath[2];
	gfloat    grind[2];
	gfloat    air;
	SoundRing valves[2];
	SoundRing knock[3];
	gfloat    whistle;                 /* turns */
	gfloat    whistle_speed;
	gfloat    whirr;
};

static void lrg_combustion_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCombustionSound, lrg_combustion_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_combustion_sound_source_init))

GType
lrg_combustion_layout_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] =
		{
			{ LRG_COMBUSTION_LAYOUT_INLINE, "LRG_COMBUSTION_LAYOUT_INLINE", "inline" },
			{ LRG_COMBUSTION_LAYOUT_V, "LRG_COMBUSTION_LAYOUT_V", "v" },
			{ LRG_COMBUSTION_LAYOUT_V_CROSS, "LRG_COMBUSTION_LAYOUT_V_CROSS", "v-cross" },
			{ LRG_COMBUSTION_LAYOUT_FLAT, "LRG_COMBUSTION_LAYOUT_FLAT", "flat" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCombustionLayout", values));
	}
	return type;
}

/* ========================================================================== */
/* How loud                                                                   */
/* ========================================================================== */

static void
read_now (LrgCombustionSound *self,
          Now                *now)
{
	now->cylinders = (guint) g_atomic_int_get (&self->cylinders);
	now->displacement = sound_get (&self->displacement);
	now->diesel = g_atomic_int_get (&self->diesel);
	now->length = sound_get (&self->length);
	now->silencer = sound_get (&self->silencer);
	now->boost = sound_get (&self->boost);
	now->turbine = sound_get (&self->turbine);
	now->rpm = sound_get (&self->rpm);
	now->load = sound_get (&self->load);
	now->running = g_atomic_int_get (&self->running);
}

/* Metres of the stroke, and of the bore: both are taken to be the same. */
static gfloat
get_bore (const Now *now)
{
	return cbrtf (4.0f * now->displacement / ((gfloat) now->cylinders * (gfloat) G_PI));
}

/* The speed it is made for, from that of its pistons: 18 m/s, 10.5 in a diesel. */
static gfloat
get_rated (const Now *now)
{
	return (now->diesel ? 10.5f : 18.0f) * 30.0f / get_bore (now);
}

/* Horsepower at a speed with a mean pressure in the cylinders. */
static gfloat
get_power (const Now *now,
           gfloat     rpm,
           gfloat     pressure)
{
	return now->displacement * rpm / 120.0f * pressure * 1e-6f * HORSEPOWER;
}

static gfloat
exhaust_level (const Now *now,
               gfloat     pressure)
{
	/* equation C-8, with 1/4 dB for each foot of pipe */
	return 119.0f + 10.0f * log10f (get_power (now, now->rpm, pressure)) - 6.0f * MIN (now->boost / 0.3f, 1.0f)
	       - 0.82f * now->length - HALF_SPACE - SILENCER * now->silencer;
}

/* Pascal at 1 m of each part. */
static void
reckon (const Now *now,
        gfloat    *parts)
{
	const gfloat push = MAX (now->load, 0.0f);
	const gfloat drag = MAX (-now->load, 0.0f);
	gfloat       pressure;
	gfloat       rated;
	gfloat       level;
	gfloat       body;

	memset (parts, 0, N_PARTS * sizeof *parts);
	if (now->rpm < 1.0f)
		return;

	/* 1.5 bar in the cylinders keep it turning, 10 are all one without a turbo has */
	pressure = now->running ? (1.5e5f + 8.5e5f * push - 1.1e5f * drag) * (1.0f + now->boost) : 1e4f;
	parts[PART_EXHAUST] = sound_pascal (exhaust_level (now, pressure));
	if (now->running && !now->diesel)
		parts[PART_CRACK] = sound_pascal (exhaust_level (now, 2.5e5f)) * sound_ease ((drag - 0.2f) / 0.5f) * sound_ease ((now->rpm - 2000.0f) / 1500.0f);

	/* equation C-6 for the speed it is made for, and less below it */
	rated = get_rated (now);
	level = 93.0f + 10.0f * log10f (get_power (now, rated, 1e6f)) - HALF_SPACE - BONNET;
	level += (now->diesel ? 30.0f : 40.0f) * log10f (MIN (now->rpm / rated, 1.3f));
	level -= (now->diesel ? 2.0f : 6.0f) * (1.0f - push);
	body = sound_pascal (level);
	if (!now->running)
		body *= 0.4f;
	parts[PART_INTAKE] = body * (now->diesel ? 0.3f : 0.4f + 0.5f * push);
	parts[PART_VALVES] = body * (now->diesel ? 0.4f : 0.6f);
	parts[PART_KNOCK] = now->diesel && now->running ? 0.85f * body : 0.0f;

	/* equation C-7 */
	if (now->boost > 0.0f && now->turbine > 0.0f)
	{
		const gfloat turbo = sound_pascal (94.0f + 5.0f * log10f (get_power (now, rated, 1e6f)) - HALF_SPACE - BONNET - AIRBOX) * now->boost;

		parts[PART_WHISTLE] = 0.6f * turbo;
		parts[PART_RUSH] = 0.8f * turbo;
	}
	if (!now->running)
		parts[PART_STARTER] = sound_pascal (82.0f) * sound_ease (now->rpm / 60.0f) * sound_ease ((450.0f - now->rpm) / 80.0f);
}

/* ========================================================================== */
/* The game's side                                                            */
/* ========================================================================== */

/* What a cylinder blows out, @x cycles after its valve opened. */
static inline gfloat
blow (gfloat x,
      gfloat rise,
      gfloat hard)
{
	gfloat all = 0.0f;

	if (x < BLOWDOWN)
	{
		const gfloat u = 1.0f - x / BLOWDOWN;

		all = hard * u * u * u * (x < rise ? sound_ease (x / rise) : 1.0f);
	}
	if (x < PUSHED_OUT)
	{
		const gfloat u = x / PUSHED_OUT;

		all += 2.0f * u * u * (1.0f - u) * (1.0f - u);
	}
	return all;
}

static inline gfloat
breathe (gfloat x)
{
	const gfloat u = x / PUSHED_OUT;

	return x < PUSHED_OUT ? 16.0f * u * u * (1.0f - u) * (1.0f - u) : 0.0f;
}

static inline gfloat
wrap (gfloat x)
{
	return x < 0.0f ? x + 1.0f : x;
}

/* Hands an engine to the audio thread. */
static void
publish (LrgCombustionSound *self,
         const gfloat       *at,
         const guint8       *to,
         guint               n,
         gboolean            changed)
{
	gdouble sum[2] = { 0.0, 0.0 };
	gdouble square[2] = { 0.0, 0.0 };
	guint   i;
	guint   k;

	/* the same engine once more, as from a game that says it with every picture: another
	 * revision would fade it out and in again */
	changed = changed || g_atomic_int_get (&self->revision) == 0 || (guint) g_atomic_int_get (&self->cylinders) != n;
	for (i = 0; i < n && !changed; i++)
		changed = sound_get (&self->firing[i]) != at[i] || g_atomic_int_get (&self->bank[i]) != to[i];
	if (!changed)
		return;

	/* pulses that run into each other swing less: how much is counted out once */
	for (k = 0; k < 720; k++)
	{
		gfloat out = 0.0f;
		gfloat in = 0.0f;

		for (i = 0; i < n; i++)
		{
			const gfloat x = wrap ((gfloat) k / 720.0f - at[i]);

			out += blow (x, 0.02f, 0.7f) * (to[i] ? SECOND_GAIN : 1.0f);
			in += breathe (x);
		}
		sum[0] += (gdouble) out;
		sum[1] += (gdouble) in;
		square[0] += (gdouble) (out * out);
		square[1] += (gdouble) (in * in);
	}
	for (i = 0; i < 2; i++)
		square[i] = MAX (square[i] / 720.0 - sum[i] / 720.0 * sum[i] / 720.0, 1e-4);

	g_atomic_int_set (&self->cylinders, (gint) n);
	for (i = 0; i < n; i++)
	{
		sound_put (&self->firing[i], at[i], 0.0f, 1.0f, 0.0f);
		g_atomic_int_set (&self->bank[i], to[i]);
	}
	sound_put (&self->exhaust_scale, (gfloat) (1.0 / sqrt (square[0])), 0.0f, 100.0f, 1.0f);
	sound_put (&self->intake_scale, (gfloat) (1.0 / sqrt (square[1])), 0.0f, 100.0f, 1.0f);
	g_atomic_int_inc (&self->revision);
}

void
lrg_combustion_sound_set_engine (LrgCombustionSound *self,
                                 guint               cylinders,
                                 gfloat              displacement,
                                 LrgCombustionLayout layout,
                                 gfloat              angle,
                                 gboolean            diesel)
{
	static const guint8 cross[8] = { 0, 1, 1, 0, 1, 0, 0, 1 };        /* 1-8-4-3-6-5-7-2, odd ones on one side */
	gfloat              at[MOST];
	guint8              to[MOST];
	gfloat              later;
	gfloat              had;
	gboolean            changed;
	guint               i;

	g_return_if_fail (LRG_IS_COMBUSTION_SOUND (self));

	cylinders = CLAMP (cylinders, 1u, MOST);
	angle = isfinite (angle) ? CLAMP (angle, 0.0f, 360.0f) : 0.0f;
	had = sound_get (&self->displacement);
	sound_put (&self->displacement, displacement, 1e-6f, 1.0f, 0.002f);
	changed = sound_get (&self->displacement) != had || g_atomic_int_get (&self->diesel) != (diesel ? 1 : 0);
	g_atomic_int_set (&self->diesel, diesel ? 1 : 0);

	/* the second bank fires its angle after the first, or a turn later if that lies
	 * more in the middle: on one pin both pistons are up once in each turn */
	later = 0.5f;
	if (layout == LRG_COMBUSTION_LAYOUT_V && angle > 0.0f && cylinders % 2 == 0)
	{
		const gfloat pairs = (gfloat) (cylinders / 2);
		const gfloat one = fmodf (angle / 720.0f * pairs, 1.0f);
		const gfloat other = fmodf ((angle + 360.0f) / 720.0f * pairs, 1.0f);

		later = fabsf (one - 0.5f) <= fabsf (other - 0.5f) ? one : other;
	}
	for (i = 0; i < cylinders; i++)
	{
		at[i] = (gfloat) i / (gfloat) cylinders;
		to[i] = 0;
		if (layout == LRG_COMBUSTION_LAYOUT_V_CROSS && cylinders == 8)
			to[i] = cross[i];
		else if (layout == LRG_COMBUSTION_LAYOUT_FLAT && cylinders % 4 == 0)
			to[i] = (guint8) ((i / 2) % 2);
		else if (layout != LRG_COMBUSTION_LAYOUT_INLINE)
		{
			to[i] = (guint8) (i % 2);
			if (cylinders % 2 == 0)
				at[i] = ((gfloat) (i / 2) + (i % 2 ? later : 0.0f)) / (gfloat) (cylinders / 2);
		}
	}
	publish (self, at, to, cylinders, changed);
}

gboolean
lrg_combustion_sound_set_firing (LrgCombustionSound *self,
                                 const gfloat       *intervals,
                                 const guint8       *banks,
                                 guint               n_intervals)
{
	gfloat  at[MOST];
	guint8  to[MOST];
	gdouble sum = 0.0;
	gdouble far = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_COMBUSTION_SOUND (self), FALSE);
	g_return_val_if_fail (intervals != NULL || n_intervals == 0, FALSE);

	if (n_intervals == 0 || n_intervals != (guint) g_atomic_int_get (&self->cylinders))
		return FALSE;
	for (i = 0; i < n_intervals; i++)
	{
		if (!isfinite (intervals[i]) || intervals[i] < 0.0f)
			return FALSE;
		sum += (gdouble) intervals[i];
	}
	if (!(sum > 0.0))
		return FALSE;
	for (i = 0; i < n_intervals; i++)
	{
		at[i] = (gfloat) (far / sum);
		to[i] = banks != NULL && banks[i] != 0 ? 1 : 0;
		far += (gdouble) intervals[i];
	}
	publish (self, at, to, n_intervals, FALSE);
	return TRUE;
}

void
lrg_combustion_sound_set_exhaust (LrgCombustionSound *self,
                                  gfloat              length,
                                  gfloat              silencer)
{
	g_return_if_fail (LRG_IS_COMBUSTION_SOUND (self));

	sound_put (&self->length, length, 0.3f, LONGEST, 3.5f);
	sound_put (&self->silencer, silencer, 0.0f, 1.0f, 0.8f);
}

void
lrg_combustion_sound_set_turbo (LrgCombustionSound *self,
                                gfloat              boost,
                                gfloat              rpm)
{
	g_return_if_fail (LRG_IS_COMBUSTION_SOUND (self));

	sound_put (&self->boost, boost, 0.0f, 5.0f, 0.0f);
	sound_put (&self->turbine, fabsf (rpm), 0.0f, 1e6f, 0.0f);
}

void
lrg_combustion_sound_set (LrgCombustionSound *self,
                          gfloat              rpm,
                          gfloat              load,
                          gboolean            running)
{
	g_return_if_fail (LRG_IS_COMBUSTION_SOUND (self));

	sound_put (&self->rpm, fabsf (rpm), 0.0f, 25000.0f, 0.0f);
	sound_put (&self->load, load, -1.0f, 1.0f, 0.0f);
	g_atomic_int_set (&self->running, running ? 1 : 0);
}

gfloat
lrg_combustion_sound_get_firing_frequency (LrgCombustionSound *self)
{
	g_return_val_if_fail (LRG_IS_COMBUSTION_SOUND (self), 0.0f);

	return sound_get (&self->rpm) / 120.0f * (gfloat) g_atomic_int_get (&self->cylinders);
}

gfloat
lrg_combustion_sound_get_level (LrgCombustionSound *self)
{
	gfloat parts[N_PARTS];
	gfloat sum = 0.0f;
	Now    now;
	guint  i;

	g_return_val_if_fail (LRG_IS_COMBUSTION_SOUND (self), 0.0f);

	read_now (self, &now);
	reckon (&now, parts);
	for (i = 0; i < N_PARTS; i++)
		sum += i == PART_CRACK ? 0.0f : parts[i] * parts[i];
	return sound_decibel (sqrtf (sum));
}

/* ========================================================================== */
/* The audio thread's side                                                    */
/* ========================================================================== */

/* All that sounds stops at once. */
static void
hush (LrgCombustionSound *self)
{
	guint i;

	memset (self->lines, 0, 2u * (self->mask + 1u) * sizeof (gfloat));
	for (i = 0; i < 2; i++)
	{
		self->pipe[i].back = self->pipe[i].end = self->pipe[i].burst = 0.0f;
		self->muffle[i] = self->breath[i] = self->grind[i] = 0.0f;
		self->valves[i].y1 = self->valves[i].y2 = 0.0f;
	}
	for (i = 0; i < 3; i++)
		self->knock[i].y1 = self->knock[i].y2 = 0.0f;
	self->slow = self->air = 0.0f;
}

/* As new, but for what the game has set. */
static void
restart (LrgCombustionSound *self)
{
	guint i;

	hush (self);
	memset (self->now, 0, sizeof self->now);
	self->left = 0;
	self->known = g_atomic_int_get (&self->revision) - 1;
	self->fade = 0.0f;
	self->speed = self->phase = self->reach = self->wander = 0.0f;
	self->whistle = self->whistle_speed = self->whirr = 0.0f;
	self->quiet = G_MAXUINT / 2;
	self->head = 0;
	self->random = self->seed * 2654435761u | 1u;
	for (i = 0; i < 8; i++)
		(void) sound_random (&self->random);
	for (i = 0; i < MOST; i++)
	{
		self->habit[i] = 1.0f + 0.03f * sound_random (&self->random);
		self->strength[i] = 1.0f;
	}
}

/* Takes over the engine that the game has set. */
static void
adopt (LrgCombustionSound *self,
       gint                revision,
       const Now          *now)
{
	const gfloat rate = (gfloat) self->rate;
	guint        i;

	self->known = revision;
	self->n = CLAMP (now->cylinders, 1u, MOST);
	for (i = 0; i < self->n; i++)
	{
		self->at[i] = sound_get (&self->firing[i]);
		self->to[i] = g_atomic_int_get (&self->bank[i]) != 0;
	}
	self->scale[0] = sound_get (&self->exhaust_scale);
	self->scale[1] = sound_get (&self->intake_scale);
	hush (self);
	sound_ring_tune (&self->valves[0], 2600.0f, 0.0012f, rate);
	sound_ring_tune (&self->valves[1], 4700.0f, 0.0008f, rate);
	/* the block of the engine, and the gas in the bore from side to side (Draper) */
	sound_ring_tune (&self->knock[0], 1100.0f, 0.003f, rate);
	sound_ring_tune (&self->knock[1], 1900.0f, 0.002f, rate);
	sound_ring_tune (&self->knock[2], 1.841f * 900.0f / ((gfloat) G_PI * get_bore (now)), 0.002f, rate);
}

/* What was in a pipe @ago samples ago. */
static inline gfloat
look_back (const LrgCombustionSound *self,
           const Pipe               *pipe,
           gfloat                    ago)
{
	const guint  whole = (guint) ago;
	const gfloat part = ago - (gfloat) whole;

	return pipe->line[(self->head - whole) & self->mask] * (1.0f - part)
	       + pipe->line[(self->head - whole - 1u) & self->mask] * part;
}

static inline gfloat
low_pass (gfloat hertz,
          gfloat rate)
{
	return 1.0f - expf (-SOUND_TAU * MIN (hertz, 0.45f * rate) / rate);
}

static void
render_block (LrgCombustionSound *self)
{
	const gint   revision = g_atomic_int_get (&self->revision);
	const gfloat rate = (gfloat) self->rate;
	const gfloat step = 1.0f / rate;
	const gfloat near = 1.0f - expf (-(gfloat) SOUND_BLOCK * step / SMOOTH);
	Now          now;
	gfloat       goal[N_PARTS];
	gfloat       from[N_PARTS];
	gfloat       slope[N_PARTS];
	gfloat       turn;             /* cycles in a sample */
	gfloat       turn_slope;
	gfloat       reach_slope;
	gfloat       fade_slope;
	gfloat       idle;
	gfloat       uneven;
	gfloat       hard;             /* how suddenly the valves let go */
	gfloat       even;             /* as loud with soft pulses as with hard ones */
	gfloat       most = 0.0f;
	gfloat       cracks;
	gfloat       tick;
	gfloat       knock;
	gfloat       whistle;
	gfloat       cut;
	gfloat       before;
	gfloat       end;
	gfloat       around;
	gfloat       loud;
	const gfloat end_pass = low_pass (2500.0f, rate);
	const gfloat dc_pass = low_pass (4.0f, rate);
	const gfloat burn = expf (-step / 0.004f);
	const gfloat in_low = low_pass (700.0f, rate);
	const gfloat in_high = low_pass (60.0f, rate);
	const gfloat grind_low = low_pass (2500.0f, rate);
	const gfloat grind_high = low_pass (500.0f, rate);
	const gfloat air_pass = low_pass (2000.0f, rate);
	guint        i;
	guint        k;
	guint        p;

	memset (self->block, 0, sizeof self->block);
	read_now (self, &now);
	reckon (&now, goal);

	/* nothing to be heard and nothing to come */
	if (goal[PART_EXHAUST] <= 0.0f && self->quiet > 2u * (self->mask + 1u))
	{
		if (self->speed > 0.0f || self->fade > 0.0f)
		{
			memset (self->now, 0, sizeof self->now);
			self->speed = self->fade = 0.0f;
			self->known = revision - 1;
			hush (self);
		}
		return;
	}

	/* another engine: out with the old one first */
	fade_slope = 0.0f;
	if (revision != self->known)
	{
		if (self->fade <= 0.0f)
		{
			adopt (self, revision, &now);
			self->reach = 0.0f;
		}
		else
			fade_slope = -MIN (self->fade, (gfloat) SOUND_BLOCK * step / 0.015f) / (gfloat) SOUND_BLOCK;
	}
	if (revision == self->known && self->fade < 1.0f)
		fade_slope = MIN (1.0f - self->fade, (gfloat) SOUND_BLOCK * step / 0.015f) / (gfloat) SOUND_BLOCK;

	/* where everything is going within this block */
	memcpy (from, self->now, sizeof from);
	for (i = 0; i < N_PARTS; i++)
	{
		self->now[i] += (goal[i] - self->now[i]) * near;
		if (self->now[i] < QUIETEST && goal[i] <= 0.0f)
			self->now[i] = 0.0f;
		slope[i] = (self->now[i] - from[i]) / (gfloat) SOUND_BLOCK;
	}
	idle = now.running ? sound_ease ((2000.0f - now.rpm) / 1200.0f) * (1.0f - MAX (now.load, 0.0f)) : 0.0f;
	self->wander += (sound_random (&self->random) - self->wander) * MIN ((gfloat) SOUND_BLOCK * step / 0.08f, 1.0f);
	before = self->speed;
	self->speed += (now.rpm / 60.0f * (1.0f + 0.08f * idle * self->wander) - self->speed) * near;
	turn = 0.5f * before * step;
	turn_slope = (0.5f * self->speed * step - turn) / (gfloat) SOUND_BLOCK;
	{
		const gfloat reach = now.length / GAS_SPEED * rate;

		if (self->reach <= 0.0f)
			self->reach = reach;
		reach_slope = (reach - self->reach) * near / (gfloat) SOUND_BLOCK;
	}

	/* what hangs on the speed and does not need to be right to the sample */
	uneven = 0.03f + 0.14f * idle;
	hard = 0.35f + 0.65f * MAX (now.load, 0.0f);
	even = 0.9f / (hard + 0.2f);
	{
		const gfloat cycles = MAX (0.5f * self->speed, 0.5f);
		const gfloat firings = cycles * (gfloat) self->n;

		cracks = 9.0f / firings;
		/* hits so strong that their ringing has a mean square of 1 */
		tick = sqrtf (4.0f / (2.0f * firings * 0.001f)) * 0.7f;
		knock = sqrtf (4.0f / (firings * 0.0024f)) * 0.55f;
	}
	{
		const gfloat aim = MIN (now.turbine / 60.0f, 0.42f * rate);

		self->whistle_speed += (aim - self->whistle_speed) * near;
		whistle = self->whistle_speed * step;
	}
	end = END * (1.0f - SWALLOWED * now.silencer);
	around = ROUND * (1.0f - SWALLOWED * now.silencer);
	loud = LOUDNESS * (1.0f - 0.25f * now.silencer);
	cut = low_pass (3500.0f * powf (0.05f, now.silencer), rate);

	for (k = 0; k < SOUND_BLOCK; k++)
	{
		const gfloat t = (gfloat) k;
		const gfloat rise = MAX ((18.0f - 9.0f * hard) / 720.0f, 5.0f * turn);
		const gfloat hiss = sound_random (&self->random);
		gfloat       out[2] = { 0.0f, 0.0f };
		gfloat       in = 0.0f;
		gfloat       hit = 0.0f;
		gfloat       bang = 0.0f;
		gfloat       sum = 0.0f;
		gfloat       all;

		turn += turn_slope;
		self->phase += turn;
		if (self->phase >= 1.0f)
			self->phase -= 1.0f;
		self->reach += reach_slope;

		for (i = 0; i < self->n; i++)
		{
			const gfloat x = wrap (self->phase - self->at[i]);
			const gfloat open = wrap (x - OPENS);

			if (x < turn)
				bang += self->habit[i] * (1.0f + 0.35f * sound_random (&self->random));
			else if (open < turn)
			{
				self->strength[i] = self->habit[i] * (1.0f + uneven * sound_random (&self->random));
				if (from[PART_CRACK] > 0.0f && 0.5f + 0.5f * sound_random (&self->random) < cracks)
					self->pipe[self->to[i]].burst += 2.0f + 2.0f * fabsf (sound_random (&self->random));
			}
			else if (wrap (x - SHUTS_OUT) < turn || wrap (x - SHUTS_IN) < turn)
				hit += 1.0f + 0.3f * sound_random (&self->random);
			if (open < PUSHED_OUT)
				out[self->to[i]] += self->strength[i] * blow (open, rise, hard);
			in += breathe (wrap (x - BREATHES));
		}

		/* into the pipes, back and forth, and what comes out of their ends */
		self->head++;
		for (p = 0; p < 2; p++)
		{
			Pipe        *pipe = &self->pipe[p];
			const gfloat reach = p ? self->reach * SECOND_PIPE : self->reach;
			const gfloat gas = (from[PART_EXHAUST] + slope[PART_EXHAUST] * t) * self->scale[0] * even * out[p] * (1.0f + 0.3f * hard * hiss);
			const gfloat fire = (from[PART_CRACK] + slope[PART_CRACK] * t) * pipe->burst * (0.6f + hiss);
			gfloat       there;

			pipe->burst = pipe->burst > 1e-4f ? pipe->burst * burn : 0.0f;
			pipe->back += (look_back (self, pipe, 2.0f * reach - 1.0f) - pipe->back) * end_pass;
			pipe->line[self->head & self->mask] = gas + fire - around * pipe->back;
			there = look_back (self, pipe, reach);
			pipe->end += (there - pipe->end) * end_pass;
			sum += (there - end * pipe->end) * (p ? SECOND_GAIN : 1.0f);
		}
		self->muffle[0] += (sum - self->muffle[0]) * cut;
		self->muffle[1] += (self->muffle[0] - self->muffle[1]) * cut;
		all = loud * self->muffle[1];

		/* the intake gulps */
		self->breath[0] += ((from[PART_INTAKE] + slope[PART_INTAKE] * t) * self->scale[1] * in * (1.0f + 0.5f * hiss) - self->breath[0]) * in_low;
		self->breath[1] += (self->breath[0] - self->breath[1]) * in_high;
		all += self->breath[0] - self->breath[1];

		/* valves, and all that turns and rubs */
		self->grind[0] += (hiss - self->grind[0]) * grind_low;
		self->grind[1] += (hiss - self->grind[1]) * grind_high;
		all += (from[PART_VALVES] + slope[PART_VALVES] * t)
		       * (sound_ring_step (&self->valves[0], hit * tick) + sound_ring_step (&self->valves[1], hit * tick)
		          + 2.0f * (self->grind[0] - self->grind[1]));
		all += (from[PART_KNOCK] + slope[PART_KNOCK] * t)
		       * (sound_ring_step (&self->knock[0], bang * knock) + sound_ring_step (&self->knock[1], bang * knock)
		          + 0.6f * sound_ring_step (&self->knock[2], bang * knock));

		if (from[PART_WHISTLE] > 0.0f)
		{
			self->whistle += whistle;
			self->whistle -= floorf (self->whistle);
			self->air += (hiss - self->air) * air_pass;
			all += (from[PART_WHISTLE] + slope[PART_WHISTLE] * t) * 1.414f * sinf (SOUND_TAU * self->whistle)
			       + (from[PART_RUSH] + slope[PART_RUSH] * t) * 1.9f * (hiss - self->air);
		}
		if (from[PART_STARTER] > 0.0f)
		{
			/* it labours each time a cylinder is pressed together; 130 teeth */
			const gfloat labour = cosf (SOUND_TAU * self->phase * (gfloat) self->n);

			self->whirr += MIN (2.0f * turn * 130.0f * (1.0f - 0.1f * labour), 0.2f);
			self->whirr -= floorf (self->whirr);
			all += (from[PART_STARTER] + slope[PART_STARTER] * t) * (1.0f - 0.4f * labour)
			       * (sinf (SOUND_TAU * self->whirr) + 0.6f * sinf (2.0f * SOUND_TAU * self->whirr) + 0.8f * (self->grind[0] - self->grind[1]));
		}
		self->slow += (all - self->slow) * dc_pass;
		all = (all - self->slow) * (self->fade + fade_slope * t);
		self->block[k] = all;
		most = MAX (most, fabsf (all));
	}
	self->fade = CLAMP (self->fade + fade_slope * (gfloat) SOUND_BLOCK, 0.0f, 1.0f);
	self->quiet = most < QUIETEST ? self->quiet + SOUND_BLOCK : 0;
}

static gboolean
lrg_combustion_sound_render (LrgAudioSource *source,
                             gfloat         *out,
                             guint           frames,
                             guint           channels,
                             guint           sample_rate)
{
	LrgCombustionSound *self = LRG_COMBUSTION_SOUND (source);

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	while (frames > 0)
	{
		guint n;
		guint i;
		guint c;

		if (self->left == 0)
		{
			render_block (self);
			self->left = SOUND_BLOCK;
		}
		n = MIN (frames, self->left);
		for (i = 0; i < n; i++)
			for (c = 0; c < channels; c++)
				out[i * channels + c] += self->block[SOUND_BLOCK - self->left + i];
		out += n * channels;
		self->left -= n;
		frames -= n;
	}
	return TRUE;
}

static void
lrg_combustion_sound_reset (LrgAudioSource *source)
{
	/* the audio thread does it, before it renders the next time */
	g_atomic_int_set (&LRG_COMBUSTION_SOUND (source)->restart, 1);
}

static void
lrg_combustion_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_combustion_sound_render;
	iface->reset = lrg_combustion_sound_reset;
}

static void
lrg_combustion_sound_finalize (GObject *object)
{
	g_free (LRG_COMBUSTION_SOUND (object)->lines);

	G_OBJECT_CLASS (lrg_combustion_sound_parent_class)->finalize (object);
}

static void
lrg_combustion_sound_class_init (LrgCombustionSoundClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_combustion_sound_finalize;
}

/* Room for the longest pipe there and back. */
static void
make_lines (LrgCombustionSound *self,
            guint               rate)
{
	const guint need = (guint) (2.0f * LONGEST * SECOND_PIPE / GAS_SPEED * (gfloat) rate) + 4u;
	guint       size = 1;

	while (size < need)
		size *= 2;
	g_free (self->lines);
	self->rate = rate;
	self->mask = size - 1u;
	self->lines = g_new0 (gfloat, 2u * size);
	self->pipe[0].line = self->lines;
	self->pipe[1].line = self->lines + size;
}

static void
lrg_combustion_sound_init (LrgCombustionSound *self)
{
	/* also one that g_object_new() made */
	make_lines (self, 48000);
	lrg_combustion_sound_set_engine (self, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
	lrg_combustion_sound_set_exhaust (self, 3.5f, 0.8f);
	restart (self);
}

LrgCombustionSound *
lrg_combustion_sound_new (guint   rate,
                          guint32 seed)
{
	LrgCombustionSound *self = g_object_new (LRG_TYPE_COMBUSTION_SOUND, NULL);

	make_lines (self, CLAMP (rate, 8000u, 192000u));
	self->seed = seed;
	restart (self);
	return self;
}
