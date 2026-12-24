/* lrg-air-microphone.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * In order: what is worn over it and the body behind it, wind and its own
 * noise, the band it hears, overload, level control that looks ahead, and a
 * soft end at full scale.
 *
 * Overload: a MEMS microphone is given an acoustic overload point, the level
 * of a sine with 10 % distortion; tanh reaches that at 1.25 of its end value
 * (Infineon IM73A135: 135 dB, noise 21 dB(A); phones have ones of about 120
 * to 130).
 *
 * Level control: that of recording codecs.  The Wolfson WM8960 data sheet
 * (rev 4.2, tables 11 and 12) gives gains up to 30 dB, a gain that falls over
 * 90 % of its range of 47 dB in 6 ms at the fastest, a hold time that doubles
 * from 2.67 ms, and a rise over the same range in 24 ms to 24.6 s.  After a
 * shot the gain is down; it comes back in a second or so and brings up what
 * is quiet.  That is why casings are heard after the shots on real
 * recordings.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-microphone.h"
#include "../audio/lrg-audio-dsp-private.h"

#define CHANNELS     (LRG_AUDIO_EFFECT_MAX_CHANNELS)
#define DELAY_FRAMES (2048)          /* 10 ms at 192 kHz */
#define CONTROL      (8)             /* frames between looks at the level */
#define GAIN_RANGE   (0.9 * 47.25)   /* dB the times of the WM8960 are for */
#define P_REF        (20e-6)

typedef struct
{
	gfloat overload;         /* dB SPL of a sine with 10 % distortion; 0: none */
	gfloat full_scale;       /* dB SPL of the peak at sample 1; 0: the overload's */
	gfloat noise;            /* dB(A) */
	gfloat low_cut;          /* Hz */
	gfloat high_cut;         /* Hz */
	gfloat max_gain;         /* dB */
	gfloat target;           /* dB below full scale */
	gfloat compression;      /* 1: every level becomes the target; 0: none */
	gfloat attack;           /* ms over the range */
	gfloat hold;             /* ms */
	gfloat release;          /* ms over the range */
	gfloat look_ahead;       /* ms */
	gfloat cover;            /* dB at 8 kHz under cloth */
	gfloat shadow;           /* dB above 2 kHz behind the body */
	gfloat facing;           /* 0 in front .. 1 behind */
	gfloat wind;             /* m/s */
	gfloat wind_screen;      /* dB */
	gfloat sensitivity;      /* of an ear to bangs, 0: never harmed */
	gfloat recovery;         /* times as fast as in life */
} Numbers;

#define N_WORDS (sizeof (Numbers) / sizeof (gint) + 1u)

struct _LrgAirMicrophone
{
	LrgAudioEffect       parent_instance;
	LrgAirMicrophoneKind kind;
	Numbers              n;

	/* The same for the audio thread, all of it or nothing: @turn is odd
	 * while it is written, and who reads then keeps what it had. */
	gint                 turn;
	gint                 words[N_WORDS];

	/* what the audio thread keeps */
	Numbers              in_use;
	gboolean             ear;
	guint                rate;
	Numbers              made_for;
	LrgDspBiquadCoef     cover_c, shadow_c, low_c, high_c, dull_c;
	LrgDspBiquadState    cover_s[CHANNELS], shadow_s[CHANNELS], low_s[CHANNELS][2], high_s[CHANNELS], dull_s[CHANNELS];
	gfloat             (*delay)[CHANNELS];     /* DELAY_FRAMES of them */
	guint                write;
	gdouble              envelope;
	gdouble              gain_db;
	gdouble              gain;
	gdouble              hold_left;
	guint                until_look;
	guint64              rng;
	gdouble              gust;
	gdouble              rumble[CHANNELS][2];
	/* ear */
	gdouble              shift_start;
	gdouble              shift_age;
	gdouble              shift;
	gdouble              dull_for;
	gdouble              reflex;
	gdouble              reflex_level;
	gdouble              tone;
	gdouble              bang;
	gdouble              bang_quiet;
	/* read by others: floats, as words */
	gint                 shown_gain;
	gint                 shown_shift;
};

G_DEFINE_FINAL_TYPE (LrgAirMicrophone, lrg_air_microphone, LRG_TYPE_AUDIO_EFFECT)

typedef struct
{
	const gchar *name;
	const gchar *blurb;
	gsize        offset;
	gfloat       min;
	gfloat       max;
} Field;

#define F(member) G_STRUCT_OFFSET (Numbers, member)

static const Field fields[] = {
	{ "overload", "Level of a sine it distorts by 10 %, in dB; 0 for never", F (overload), 0.0f, 200.0f },
	{ "full-scale", "Peak that fills the samples, in dB; 0 for where it overloads", F (full_scale), 0.0f, 220.0f },
	{ "noise", "Its own noise in dB(A)", F (noise), -20.0f, 80.0f },
	{ "low-cut", "Hz below which it hears little", F (low_cut), 1.0f, 2000.0f },
	{ "high-cut", "Hz above which it hears little", F (high_cut), 500.0f, 90000.0f },
	{ "max-gain", "Most the level control adds, in dB", F (max_gain), 0.0f, 60.0f },
	{ "target", "Peak it aims at, in dB of full scale", F (target), -40.0f, 0.0f },
	{ "compression", "Share of a difference in level it takes away", F (compression), 0.0f, 1.0f },
	{ "attack", "Time to turn down over its range, in ms", F (attack), 0.1f, 10000.0f },
	{ "hold", "Time before it turns up again, in ms", F (hold), 0.0f, 50000.0f },
	{ "release", "Time to turn up over its range, in ms", F (release), 1.0f, 50000.0f },
	{ "look-ahead", "How far it looks ahead, in ms", F (look_ahead), 0.0f, 10.0f },
	{ "cover", "Loss at 8 kHz through cloth over it, in dB", F (cover), 0.0f, 40.0f },
	{ "shadow", "Loss of high notes from behind the body, in dB", F (shadow), 0.0f, 40.0f },
	{ "facing", "Where the sound is: 0 in front, 1 behind the body", F (facing), 0.0f, 1.0f },
	{ "wind", "Speed of the air at it, in m/s", F (wind), 0.0f, 100.0f },
	{ "wind-screen", "What its screen takes from the noise of wind, in dB", F (wind_screen), 0.0f, 60.0f },
	{ "sensitivity", "How much bangs harm an ear; 0 for not at all", F (sensitivity), 0.0f, 10.0f },
	{ "recovery", "How much faster than in life hearing comes back", F (recovery), 0.0f, 1e6f }
};

#define N_FIELDS G_N_ELEMENTS (fields)

static const Numbers kinds[] = {
	/* measuring: GRAS 46DP, what Routh and Maher used: 6.5 Hz to 70 kHz, to
	 * 178 dB.  A sample of 1 is 180 dB. */
	{ 0.0f, 180.0f, 40.0f, 6.5f, 70000.0f, 0.0f, 0.0f, 0.0f, 6.0f, 0.0f, 1536.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f },
	/* body camera: band, cloth, shadow and screen are estimates */
	{ 135.0f, 0.0f, 24.0f, 60.0f, 14000.0f, 30.0f, -6.0f, 0.65f, 6.0f, 171.0f, 1536.0f, 6.0f, 3.0f, 12.0f, 0.0f, 0.0f, 15.0f, 0.0f, 1.0f },
	/* phone */
	{ 124.0f, 0.0f, 28.0f, 110.0f, 16000.0f, 24.0f, -6.0f, 0.75f, 6.0f, 43.0f, 768.0f, 6.0f, 0.0f, 4.0f, 0.0f, 0.0f, 10.0f, 0.0f, 1.0f },
	/* ear: a sample of 1 is 126 dB, above which it only gets denser */
	{ 0.0f, 126.0f, 5.0f, 16.0f, 18000.0f, 0.0f, 0.0f, 0.0f, 6.0f, 0.0f, 1536.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 25.0f, 1.0f, 1.0f }
};

enum
{
	PROP_0,
	PROP_KIND,
	PROP_NUMBERS
};

GType
lrg_air_microphone_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_MICROPHONE_MEASURING, "LRG_AIR_MICROPHONE_MEASURING", "measuring" },
			{ LRG_AIR_MICROPHONE_BODY_CAMERA, "LRG_AIR_MICROPHONE_BODY_CAMERA", "body-camera" },
			{ LRG_AIR_MICROPHONE_PHONE, "LRG_AIR_MICROPHONE_PHONE", "phone" },
			{ LRG_AIR_MICROPHONE_EAR, "LRG_AIR_MICROPHONE_EAR", "ear" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirMicrophoneKind", values));
	}
	return type;
}

static gfloat *
number (LrgAirMicrophone *self,
        guint             i)
{
	return (gfloat *) ((guint8 *) &self->n + fields[i].offset);
}

static gdouble
pascal (gdouble db)
{
	return P_REF * pow (10.0, db / 20.0);
}

/* the value tanh of the pressure ends at; 0 without overload */
static gdouble
end_of (const Numbers *n)
{
	return n->overload > 0.0f ? pascal (n->overload) * G_SQRT2 / 1.25 : 0.0;
}

static gdouble
full_scale_of (const Numbers *n)
{
	gdouble end = end_of (n);

	if (n->full_scale > 0.0f)
		return pascal (n->full_scale);
	/* neither is said: as the measuring one */
	return end > 0.0 ? end : pascal (180.0);
}

/* Hands the numbers to the audio thread. */
static void
publish (LrgAirMicrophone *self)
{
	gint  words[N_WORDS];
	guint i;

	memcpy (words, &self->n, sizeof self->n);
	words[N_WORDS - 1u] = self->kind == LRG_AIR_MICROPHONE_EAR;
	g_atomic_int_inc (&self->turn);
	for (i = 0; i < N_WORDS; i++)
		g_atomic_int_set (&self->words[i], words[i]);
	g_atomic_int_inc (&self->turn);
}

static void
show (gint   *word,
      gdouble value)
{
	gfloat f = (gfloat) value;
	gint   i;

	memcpy (&i, &f, sizeof i);
	g_atomic_int_set (word, i);
}

static gdouble
shown (gint *word)
{
	gint   i = g_atomic_int_get (word);
	gfloat f;

	memcpy (&f, &i, sizeof f);
	return f;
}

/* ==========================================================================
 * The audio thread
 * ========================================================================== */

static void
take_numbers (LrgAirMicrophone *self)
{
	gint  words[N_WORDS];
	gint  turn = g_atomic_int_get (&self->turn);
	guint i;

	if (turn & 1)
		return;
	for (i = 0; i < N_WORDS; i++)
		words[i] = g_atomic_int_get (&self->words[i]);
	if (g_atomic_int_get (&self->turn) != turn)
		return;
	memcpy (&self->in_use, words, sizeof self->in_use);
	self->ear = words[N_WORDS - 1u];
}

static void
forget (LrgAirMicrophone *self)
{
	memset (self->cover_s, 0, sizeof self->cover_s);
	memset (self->shadow_s, 0, sizeof self->shadow_s);
	memset (self->low_s, 0, sizeof self->low_s);
	memset (self->high_s, 0, sizeof self->high_s);
	memset (self->dull_s, 0, sizeof self->dull_s);
	memset (self->delay, 0, sizeof (gfloat) * DELAY_FRAMES * CHANNELS);
	memset (self->rumble, 0, sizeof self->rumble);
	self->write = 0;
	self->envelope = 0.0;
	/* it has been listening to a quiet place */
	take_numbers (self);
	self->gain_db = self->in_use.max_gain;
	self->gain = pow (10.0, self->gain_db / 20.0);
	self->hold_left = 0.0;
	self->until_look = 0;
	self->rng = lrg_dsp_rng_seed (0x6d6963);
	self->gust = 0.0;
	self->shift_start = 0.0;
	self->shift_age = 0.0;
	self->shift = 0.0;
	self->dull_for = -1.0;
	self->reflex = 0.0;
	self->reflex_level = 0.0;
	self->tone = 0.0;
	self->bang = 0.0;
	self->bang_quiet = 0.0;
	show (&self->shown_gain, self->gain_db);
	show (&self->shown_shift, 0.0);
}

static void
design (LrgAirMicrophone *self,
        const Numbers    *n,
        guint             rate)
{
	lrg_dsp_biquad_design (&self->cover_c, LRG_DSP_BIQUAD_HIGHSHELF, 3000.0, 0.6, -n->cover, rate);
	lrg_dsp_biquad_design (&self->shadow_c, LRG_DSP_BIQUAD_HIGHSHELF, 900.0, 0.6, -n->shadow * n->facing, rate);
	lrg_dsp_biquad_design (&self->high_c, LRG_DSP_BIQUAD_LOWPASS, n->high_cut, 0.707, 0.0, rate);
	/* Butterworth by hand: the shared design stops at 10 Hz */
	{
		gdouble k = tan (G_PI * MIN (n->low_cut, 0.4 * rate) / rate);
		gdouble a0 = 1.0 + G_SQRT2 * k + k * k;

		self->low_c.b0 = 1.0 / a0;
		self->low_c.b1 = -2.0 / a0;
		self->low_c.b2 = 1.0 / a0;
		self->low_c.a1 = 2.0 * (k * k - 1.0) / a0;
		self->low_c.a2 = (1.0 - G_SQRT2 * k + k * k) / a0;
	}
	self->made_for = *n;
	self->rate = rate;
}

/* What bangs do to hearing.  @peak is the pressure of one.
 *
 * Above 140 dB, the limit for unprotected ears, each adds 0.9 dB for each dB
 * over, less the more there is.  Two minutes after small arms some 10 to
 * 40 dB at 4 kHz are reported; the growth is an estimate in that range.  It
 * comes back with the logarithm of time, in 16 hours. */
static void
harm (LrgAirMicrophone *self,
      gdouble           peak,
      gdouble           sensitivity)
{
	gdouble over = 20.0 * log10 (MAX (peak, 1e-9) / P_REF) - 140.0;

	if (over <= 0.0 || sensitivity <= 0.0)
		return;
	self->shift = MIN (self->shift + 0.9 * over * sensitivity * (1.0 - self->shift / 60.0), 60.0);
	self->shift_start = self->shift;
	self->shift_age = 0.0;
}

static void
heal (LrgAirMicrophone *self,
      gdouble           seconds)
{
	const gdouble first = 120.0;
	const gdouble all = 57600.0;

	self->shift_age += seconds;
	self->shift = self->shift_start * MAX (1.0 - log1p (self->shift_age / first) / log1p (all / first), 0.0);
}

static void
lrg_air_microphone_process (LrgAudioEffect *effect,
                            gfloat         *frames,
                            guint           n_frames,
                            guint           channels,
                            guint           sample_rate)
{
	LrgAirMicrophone *self = LRG_AIR_MICROPHONE (effect);
	const Numbers     n = (take_numbers (self), self->in_use);
	const gboolean    ear = self->ear;
	const gdouble     end = end_of (&n);
	const gdouble     full = full_scale_of (&n);
	/* even noise with that level behind an A filter, which lets as much
	 * white noise through as a band of 12.9 kHz */
	const gdouble     noise = pascal (n.noise) * sqrt (3.0 * 0.5 * sample_rate / 12900.0);
	const guint       ahead = MIN ((guint) (n.look_ahead * 1e-3 * sample_rate), DELAY_FRAMES - 1);
	const gdouble     down = GAIN_RANGE / MAX (n.attack * 1e-3 * sample_rate, 1.0) * CONTROL;
	const gdouble     up = GAIN_RANGE / MAX (n.release * 1e-3 * sample_rate, 1.0) * CONTROL;
	const gdouble     fall = exp (-1.0 / (0.03 * sample_rate));
	/* Wind makes pressure of its own at the microphone: about a fifth of
	 * the push of the wind, below the notes of eddies its size. */
	const gdouble     blow = 0.2 * 1.204 * n.wind * n.wind * pow (10.0, -n.wind_screen / 20.0);
	const gdouble     eddies = 1.0 - exp (-2.0 * G_PI * CLAMP (2.0 * n.wind, 2.0, 400.0) / sample_rate);
	guint             i;
	guint             c;

	if (sample_rate != self->rate || memcmp (&n, &self->made_for, sizeof n) != 0)
		design (self, &n, sample_rate);

	for (i = 0; i < n_frames; i++)
	{
		gfloat  *frame = frames + (gsize) i * channels;
		gfloat  *kept = self->delay[self->write];
		gfloat  *due = self->delay[(self->write + DELAY_FRAMES - ahead) % DELAY_FRAMES];
		gdouble  loudest = 0.0;
		gdouble  outside = 0.0;

		if (n.wind > 0.0f)
			self->gust += (lrg_dsp_rng_noise (&self->rng) * 30.0 * sqrt (sample_rate / 48000.0) - self->gust) * (2.0 / sample_rate);
		for (c = 0; c < channels; c++)
		{
			/* more than any blast: beyond, floats end */
			gdouble x = isfinite (frame[c]) ? CLAMP (frame[c], -1e9f, 1e9f) : 0.0;

			outside = MAX (outside, fabs (x));
			if (n.cover > 0.0f)
				x = lrg_dsp_biquad_tick (&self->cover_c, &self->cover_s[c], x);
			if (n.shadow > 0.0f && n.facing > 0.0f)
				x = lrg_dsp_biquad_tick (&self->shadow_c, &self->shadow_s[c], x);
			if (n.wind > 0.0f)
			{
				gdouble w = lrg_dsp_rng_noise (&self->rng);

				self->rumble[c][0] += (w - self->rumble[c][0]) * eddies;
				self->rumble[c][1] += (self->rumble[c][0] - self->rumble[c][1]) * eddies;
				/* noise through two such filters keeps this much */
				x += blow * MAX (1.0 + self->gust, 0.2) * self->rumble[c][1] / sqrt (eddies / 12.0);
			}
			x = lrg_dsp_biquad_tick (&self->low_c, &self->low_s[c][0], x);
			x += noise * lrg_dsp_rng_noise (&self->rng);
			if (end > 0.0)
				x = end * tanh (x / end);
			if (n.high_cut < 0.45f * sample_rate)
				x = lrg_dsp_biquad_tick (&self->high_c, &self->high_s[c], x);
			x /= full;
			kept[c] = (gfloat) x;
			loudest = MAX (loudest, fabs (x));
		}
		self->write = (self->write + 1) % DELAY_FRAMES;

		self->envelope = MAX (loudest, self->envelope * fall);
		if (ear)
		{
			/* one bang is the highest pressure until 30 ms are quieter */
			if (outside > self->bang)
			{
				self->bang = outside;
				self->bang_quiet = 0.0;
			}
			else if (self->bang > 0.0)
			{
				self->bang_quiet += 1.0 / sample_rate;
				if (self->bang_quiet > 0.03)
				{
					harm (self, self->bang, n.sensitivity);
					self->bang = 0.0;
				}
			}
			self->reflex_level = MAX (outside, self->reflex_level * fall);
		}
		if (self->until_look == 0)
		{
			gdouble level = 20.0 * log10 (self->envelope + 1e-9);
			gdouble want = CLAMP (n.compression * (n.target - level), 0.0, n.max_gain);

			self->until_look = CONTROL;
			if (want < self->gain_db)
			{
				self->gain_db = MAX (self->gain_db - down, want);
				self->hold_left = n.hold * 1e-3 * sample_rate;
			}
			else if (self->hold_left > 0.0)
				self->hold_left -= CONTROL;
			else
				self->gain_db = MIN (self->gain_db + up, want);
			self->gain = pow (10.0, self->gain_db / 20.0);
			if (ear)
			{
				/* the stapedius: from 85 dB on, up to 15 dB, in a tenth of a
				 * second; lets go in half of one */
				gdouble loud = 20.0 * log10 (self->reflex_level / P_REF + 1e-9);
				gdouble pull = CLAMP ((loud - 85.0) * 0.5, 0.0, 15.0);
				gdouble step = (gdouble) CONTROL / sample_rate / (pull > self->reflex ? 0.1 : 0.5);

				self->reflex += (pull - self->reflex) * MIN (step, 1.0);
				if (self->shift > 0.01)
					heal (self, (gdouble) CONTROL / sample_rate * n.recovery);
				if (fabs (self->shift - self->dull_for) > 0.25)
				{
					lrg_dsp_biquad_design (&self->dull_c, LRG_DSP_BIQUAD_HIGHSHELF, 1800.0, 0.6, -self->shift, sample_rate);
					self->dull_for = self->shift;
				}
				self->gain = pow (10.0, -(self->reflex + 0.25 * self->shift) / 20.0);
			}
		}
		self->until_look--;

		if (ear && self->shift > 1.0)
			self->tone += 2.0 * G_PI * 5200.0 / sample_rate;
		if (self->tone > 2.0 * G_PI)
			self->tone -= 2.0 * G_PI;
		for (c = 0; c < channels; c++)
		{
			gdouble y = due[c] * self->gain;

			if (ear)
			{
				y = lrg_dsp_biquad_tick (&self->dull_c, &self->dull_s[c], y);
				/* ringing: matched by a tone of some 40 to 65 dB */
				if (self->shift > 1.0)
					y += pascal (35.0 + 0.55 * self->shift) / full * sin (self->tone) * MIN ((self->shift - 1.0) / 6.0, 1.0);
			}
			/* a soft end above 0.8 */
			if (y > 0.8)
				y = 0.8 + 0.2 * tanh ((y - 0.8) / 0.2);
			else if (y < -0.8)
				y = -0.8 + 0.2 * tanh ((y + 0.8) / 0.2);
			frame[c] = (gfloat) y;
		}
	}
	show (&self->shown_gain, ear ? -self->reflex : self->gain_db);
	show (&self->shown_shift, self->shift);
}

static void
lrg_air_microphone_reset (LrgAudioEffect *effect)
{
	forget (LRG_AIR_MICROPHONE (effect));
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_air_microphone_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgAirMicrophone *self = LRG_AIR_MICROPHONE (object);

	if (prop_id == PROP_KIND)
		g_value_set_enum (value, self->kind);
	else if (prop_id >= PROP_NUMBERS && prop_id < PROP_NUMBERS + N_FIELDS)
		g_value_set_float (value, *number (self, prop_id - PROP_NUMBERS));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_air_microphone_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgAirMicrophone *self = LRG_AIR_MICROPHONE (object);

	if (prop_id == PROP_KIND)
		lrg_air_microphone_set_kind (self, g_value_get_enum (value));
	else if (prop_id >= PROP_NUMBERS && prop_id < PROP_NUMBERS + N_FIELDS)
	{
		*number (self, prop_id - PROP_NUMBERS) = g_value_get_float (value);
		publish (self);
	}
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_air_microphone_finalize (GObject *object)
{
	g_free (LRG_AIR_MICROPHONE (object)->delay);
	G_OBJECT_CLASS (lrg_air_microphone_parent_class)->finalize (object);
}

static void
lrg_air_microphone_class_init (LrgAirMicrophoneClass *klass)
{
	GObjectClass        *object_class = G_OBJECT_CLASS (klass);
	LrgAudioEffectClass *effect_class = LRG_AUDIO_EFFECT_CLASS (klass);
	guint                i;

	object_class->finalize = lrg_air_microphone_finalize;
	object_class->get_property = lrg_air_microphone_get_property;
	object_class->set_property = lrg_air_microphone_set_property;
	effect_class->process = lrg_air_microphone_process;
	effect_class->reset = lrg_air_microphone_reset;

	/**
	 * LrgAirMicrophone:kind:
	 *
	 * What listens.  Setting it sets every number.
	 *
	 * Since: 0.35
	 */
	g_object_class_install_property (object_class, PROP_KIND,
		g_param_spec_enum ("kind", NULL, "What listens", LRG_TYPE_AIR_MICROPHONE_KIND, LRG_AIR_MICROPHONE_MEASURING,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
	for (i = 0; i < N_FIELDS; i++)
		g_object_class_install_property (object_class, PROP_NUMBERS + i,
			g_param_spec_float (fields[i].name, NULL, fields[i].blurb, fields[i].min, fields[i].max,
			                    *(const gfloat *) ((const guint8 *) &kinds[0] + fields[i].offset),
			                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_air_microphone_init (LrgAirMicrophone *self)
{
	self->n = kinds[LRG_AIR_MICROPHONE_MEASURING];
	publish (self);
	self->delay = g_malloc0 (sizeof (gfloat) * DELAY_FRAMES * CHANNELS);
	forget (self);
}

LrgAirMicrophone *
lrg_air_microphone_new (LrgAirMicrophoneKind kind)
{
	LrgAirMicrophone *self = g_object_new (LRG_TYPE_AIR_MICROPHONE, "kind", kind, NULL);

	forget (self);
	return self;
}

void
lrg_air_microphone_set_kind (LrgAirMicrophone     *self,
                             LrgAirMicrophoneKind  kind)
{
	g_return_if_fail (LRG_IS_AIR_MICROPHONE (self));
	g_return_if_fail ((guint) kind < G_N_ELEMENTS (kinds));
	self->kind = kind;
	self->n = kinds[kind];
	publish (self);
}

LrgAirMicrophoneKind
lrg_air_microphone_get_kind (LrgAirMicrophone *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MICROPHONE (self), LRG_AIR_MICROPHONE_MEASURING);
	return self->kind;
}

gdouble
lrg_air_microphone_get_full_scale (LrgAirMicrophone *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MICROPHONE (self), 1.0);
	return full_scale_of (&self->n);
}

gdouble
lrg_air_microphone_get_latency (LrgAirMicrophone *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MICROPHONE (self), 0.0);
	return self->n.look_ahead * 1e-3;
}

gdouble
lrg_air_microphone_get_gain (LrgAirMicrophone *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MICROPHONE (self), 0.0);
	return shown (&self->shown_gain);
}

gdouble
lrg_air_microphone_get_threshold_shift (LrgAirMicrophone *self)
{
	g_return_val_if_fail (LRG_IS_AIR_MICROPHONE (self), 0.0);
	return shown (&self->shown_shift);
}
