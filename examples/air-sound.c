/* air-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sound that travels through a level.  A pistol in a bathroom heard from
 * further and further away, somebody talking in the next room, steps, a door
 * that shuts: rendered to files by the same LrgAirSound a game plays live.
 *
 *   air-sound --bake FILE.rair          work out and keep the responses
 *   air-sound --bake FILE.rair --level LEVEL.rlevel
 *                                       the same for any level with air-sound3d
 *   air-sound --out DIR                 the scenes, as 48 kHz stereo files
 *   air-sound --compare                 live, fine and exact, octave by octave
 *   air-sound --finer                   the waves its rule for high notes is held
 *                                       against; minutes, on a graphics card
 *   air-sound --bench                   what it costs
 *
 * Clips whose names begin alike have one gain: how loud they are against each
 * other is how loud it would be.  Nothing is played.
 *
 * The shot is a Friedlander wave of 157 dB peak at 1 m with a positive phase
 * of 0.6 ms, the voice a row of vowels at 66 dB, steps 55 dB, the door 85 dB.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

static const gchar *license_text =
	"air-sound - sound that travels through a level\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define RATE  48000u
#define FRAME 800u          /* samples between updates: 60 a second */

/* ==========================================================================
 * Places
 * ========================================================================== */

typedef struct
{
	const gchar *file;
	gfloat       min[3];
	gfloat       size[3];
} Level;

static const Level flat = { "flat-furnished.rlevel", { -3.0f, -0.5f, -6.0f }, { 20.0f, 6.0f, 18.0f } };
static const Level bare_flat = { "flat.rlevel", { -3.0f, -0.5f, -6.0f }, { 20.0f, 6.0f, 18.0f } };
static const Level hall = { "hall-furnished.rlevel", { -2.0f, -0.5f, -2.0f }, { 30.0f, 12.0f, 24.0f } };
static const Level bare_hall = { "hall.rlevel", { -2.0f, -0.5f, -2.0f }, { 30.0f, 12.0f, 24.0f } };

typedef struct
{
	const gchar *name;
	gfloat       at[3];
	gfloat       look[3];
} Spot;

static const gfloat bathroom[3] = { 3.3f, 1.4f, 6.7f };
static const gfloat stage[3] = { 7.8f, 1.4f, 8.5f };

static const Spot flat_ears[] = {
	{ "1-in-the-bathroom", { 2.5f, 1.6f, 6.1f }, { 0.8f, 0.0f, 0.6f } },
	{ "2-corridor-4m", { 6.4f, 1.6f, 4.8f }, { -1.0f, 0.0f, 0.0f } },
	{ "3-corridor-8m", { 11.2f, 1.6f, 4.8f }, { -1.0f, 0.0f, 0.0f } },
	{ "4-round-the-corner", { 13.2f, 1.6f, 1.6f }, { 0.0f, 0.0f, 1.0f } },
	{ "5-room-a", { 5.6f, 1.6f, 8.4f }, { 0.0f, 0.0f, -1.0f } },
	{ "6-outside", { 9.7f, 1.6f, -1.0f }, { 0.0f, 0.0f, 1.0f } }
};

static const Spot hall_ears[] = {
	{ "1-near", { 10.5f, 1.6f, 9.5f }, { -1.0f, 0.0f, 0.0f } },
	{ "2-far-end", { 23.8f, 2.5f, 15.6f }, { -1.0f, 0.0f, -0.4f } },
	{ "3-outside-the-gate", { 13.0f, 1.6f, -1.2f }, { 0.0f, 0.0f, 1.0f } }
};

/* From the bathroom through the corridor and round the corner. */
static const gfloat walk[][3] = {
	{ 2.5f, 1.6f, 6.1f }, { 3.2f, 1.6f, 5.9f }, { 3.4f, 1.6f, 5.0f }, { 5.0f, 1.6f, 4.8f }, { 12.6f, 1.6f, 4.8f }, { 13.2f, 1.6f, 4.2f },
	{ 13.2f, 1.6f, 1.6f }
};

/* A point @far metres along a way. */
static void
along (const gfloat (*way)[3],
       guint        n,
       gfloat       far,
       gfloat      *out,
       gfloat      *ahead)
{
	guint i;
	guint k;

	for (i = 0; i + 1u < n; i++)
	{
		gfloat d[3];
		gfloat length = 0.0f;

		for (k = 0; k < 3; k++)
		{
			d[k] = way[i + 1u][k] - way[i][k];
			length += d[k] * d[k];
		}
		length = sqrtf (length);
		if (far <= length || i + 2u == n)
		{
			const gfloat t = MIN (far / length, 1.0f);

			for (k = 0; k < 3; k++)
			{
				out[k] = way[i][k] + d[k] * t;
				if (ahead != NULL)
					ahead[k] = d[k] / length;
			}
			return;
		}
		far -= length;
	}
}

typedef struct
{
	LrgWorld3D      *world;
	LrgLevel        *level;
	LrgAirGrid      *grid;
	LrgAirSnapshot  *snap;
	LrgAirResponses *responses;
} Place;

static void
place_clear (Place *place)
{
	g_clear_object (&place->responses);
	g_clear_pointer (&place->snap, lrg_air_snapshot_unref);
	g_clear_object (&place->grid);
	g_clear_object (&place->level);
	g_clear_object (&place->world);
}

static gboolean
place_load (Place        *place,
            const gchar  *data,
            const Level  *level,
            gfloat        cell,
            GError      **error)
{
	g_autofree gchar *path = g_build_filename (data, level->file, NULL);

	memset (place, 0, sizeof *place);
	place->world = lrg_world3d_new ();
	place->level = lrg_level_load_world3d (path, place->world, error);
	if (place->level == NULL)
	{
		place_clear (place);
		return FALSE;
	}
	place->grid = lrg_air_grid_new (level->min, level->size, cell);
	lrg_air_grid_sync_world (place->grid, place->world);
	lrg_air_grid_update (place->grid);
	place->snap = lrg_air_grid_ref_snapshot (place->grid);
	place->responses = lrg_air_responses_new ();
	return TRUE;
}

static gboolean
measure (Place         *place,
         guint          level,
         gfloat         seconds,
         LrgGpuCompute *compute)
{
	g_autoptr(GError) error = NULL;

	if (lrg_air_responses_measure (place->responses, place->snap, level, 0, seconds, 0.0f, LRG_AIR_BACKEND_AUTO, compute, &error))
		return TRUE;
	g_printerr ("air-sound: %s\n", error->message);
	return FALSE;
}

/* ==========================================================================
 * Sounds, in pascal at 1 m
 * ========================================================================== */

static gfloat
pascal_of (gfloat decibels)
{
	return 20e-6f * powf (10.0f, 0.05f * decibels);
}

static gfloat *
make_shot (guint *out_n)
{
	const gdouble phase = 0.0006;
	const guint   n = (guint) (0.012 * RATE);
	gfloat       *shot = g_new (gfloat, n);
	guint         i;
	guint         k;

	for (i = 0; i < n; i++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < 16; k++)
		{
			const gdouble t = (i + (k + 0.5) / 16.0) / RATE;

			sum += (1.0 - t / phase) * exp (-t / phase) / 16.0;
		}
		shot[i] = (gfloat) sum * pascal_of (157.0f);
	}
	*out_n = n;
	return shot;
}

/* Two poles at @f, @wide Hz wide. */
static gdouble
ring (gdouble *state,
      gdouble  in,
      gdouble  f,
      gdouble  wide)
{
	const gdouble r = exp (-G_PI * wide / RATE);
	const gdouble out = in * (1.0 - r) + 2.0 * r * cos (2.0 * G_PI * f / RATE) * state[0] - r * r * state[1];

	state[1] = state[0];
	state[0] = out;
	return out;
}

/* Scales to @decibels, the mean of the square over the loud parts. */
static void
set_level (gfloat *x,
           guint   n,
           gfloat  decibels)
{
	gdouble sum = 0.0;
	guint   loud = 0;
	gfloat  peak = 0.0f;
	guint   i;

	for (i = 0; i < n; i++)
		peak = MAX (peak, fabsf (x[i]));
	for (i = 0; i < n; i++)
		if (fabsf (x[i]) > 0.02f * peak)
		{
			sum += (gdouble) x[i] * x[i];
			loud++;
		}
	for (i = 0; i < n; i++)
		x[i] *= pascal_of (decibels) / (gfloat) sqrt (sum / MAX (loud, 1u));
}

/* No words, but the melody, the vowels and the hisses of speech. */
static gfloat *
make_voice (guint n)
{
	static const gdouble vowels[5][3] = { { 730, 1090, 2440 }, { 530, 1840, 2480 }, { 270, 2290, 3010 }, { 570, 840, 2410 }, { 300, 870, 2240 } };
	g_autoptr(GRand)     rand = g_rand_new_with_seed (11);
	gfloat              *x = g_new (gfloat, n);
	gdouble              state[4][2] = { { 0.0 } };
	gdouble              phase = 0.0;
	gdouble              f[3] = { 730, 1090, 2440 };
	gdouble              t = 0.0;
	gdouble              length = 0.2;
	gdouble              strength = 1.0;
	gdouble              pitch = 120.0;
	guint                vowel = 0;
	guint                syllable = 0;
	gboolean             hiss = FALSE;
	guint                i;
	guint                k;

	for (i = 0; i < n; i++)
	{
		const gdouble at = t / length;
		const gdouble open = at < 0.15 ? at / 0.15 : at > 0.75 ? MAX (1.0 - (at - 0.75) / 0.25, 0.0) : 1.0;
		gdouble       source;
		gdouble       out = 0.0;

		t += 1.0 / RATE;
		if (t >= length)
		{
			t = 0.0;
			syllable++;
			vowel = (guint) g_rand_int_range (rand, 0, 5);
			length = g_rand_double_range (rand, 0.12, 0.26);
			strength = syllable % 9u == 8u ? 0.0 : g_rand_double_range (rand, 0.5, 1.0);
			hiss = g_rand_double (rand) < 0.4;
			pitch = 135.0 - 5.0 * (syllable % 9u) + g_rand_double_range (rand, -8.0, 8.0);
		}
		phase += pitch * (1.0 + 0.01 * sin (31.0 * i / RATE)) / RATE;
		phase -= floor (phase);
		/* the cords: open slowly, shut at once */
		source = phase < 0.6 ? sin (G_PI * phase / 0.6) * (phase / 0.6) - 0.32 : -0.32;
		for (k = 0; k < 3; k++)
		{
			f[k] += (vowels[vowel][k] - f[k]) * 0.0006;
			out += ring (state[k], source, f[k], 60.0 + 30.0 * k) * (k == 0 ? 1.0 : k == 1 ? 0.8 : 0.6);
		}
		out *= open * strength;
		if (hiss && at < 0.35)
			out += 0.5 * strength * ring (state[3], g_rand_double_range (rand, -1.0, 1.0), 5500.0, 2500.0) * sin (G_PI * at / 0.35);
		else
			(void) ring (state[3], 0.0, 5500.0, 2500.0);
		x[i] = (gfloat) out;
	}
	set_level (x, n, 66.0f);
	return x;
}

/* A thump of @low Hz and a click on top. */
static gfloat *
make_thump (gdouble  low,
            gdouble  seconds,
            gfloat   decibels,
            guint    seed,
            guint   *out_n)
{
	const guint      n = (guint) (seconds * RATE);
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	gfloat          *x = g_new (gfloat, n);
	gdouble          a[2] = { 0.0, 0.0 };
	gdouble          b[2] = { 0.0, 0.0 };
	gdouble          c[2] = { 0.0, 0.0 };
	guint            i;

	for (i = 0; i < n; i++)
	{
		const gdouble t = (gdouble) i / RATE;
		const gdouble noise = g_rand_double_range (rand, -1.0, 1.0);

		x[i] = (gfloat) ((6.0 * ring (a, noise, low, 40.0) * exp (-t * 6.0 / seconds)
		                  + 2.0 * ring (b, noise, 6.0 * low, 200.0) * exp (-t * 14.0 / seconds)
		                  + 0.8 * ring (c, noise, 2600.0, 1800.0) * exp (-t * 40.0 / seconds)) * MIN (t * 2000.0, 1.0));
	}
	set_level (x, n, decibels);
	*out_n = n;
	return x;
}

/* A head that talks: roughly what has been measured around mouths (Chu and
 * Warnock, 2002), rounded. */
static void
mouth (gfloat *out)
{
	static const gfloat behind[LRG_AIR_N_BANDS] = { -1.0f, -2.0f, -4.0f, -6.0f, -7.0f, -11.0f, -15.0f, -20.0f };
	guint               b;
	guint               a;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
		for (a = 0; a < LRG_AIR_N_ANGLES; a++)
		{
			const gfloat t = (gfloat) a / (gfloat) (LRG_AIR_N_ANGLES - 1);

			out[b * LRG_AIR_N_ANGLES + a] = behind[b] * t * t * (3.0f - 2.0f * t);
		}
}

/* ==========================================================================
 * Rendering
 * ========================================================================== */

typedef struct
{
	gchar  *name;
	gfloat *samples;        /* pascal, left and right */
	guint   frames;
} Clip;

static void
clip_clear (gpointer data)
{
	Clip *clip = data;

	g_free (clip->name);
	g_free (clip->samples);
}

static GArray *
clips_new (void)
{
	GArray *clips = g_array_new (FALSE, TRUE, sizeof (Clip));

	g_array_set_clear_func (clips, clip_clear);
	return clips;
}

static LrgAirSound *
quiet_sound (Place *place)
{
	LrgAirSound *sound = lrg_air_sound_new (RATE, 32);

	lrg_air_sound_set_offline (sound, TRUE);
	/* everything was worked out before */
	lrg_air_sound_set_live (sound, 0.0f, 0.5f, 12.0f, NULL);
	lrg_air_sound_set_grid (sound, place->grid);
	lrg_air_sound_set_responses (sound, place->responses);
	return sound;
}

/* The loudest 50 ms, decibels. */
static gdouble
loudest (const gfloat *x,
         guint         frames)
{
	const guint window = RATE / 20u;
	gdouble     sum = 0.0;
	gdouble     most = 1e-30;
	guint       i;

	for (i = 0; i < frames; i++)
	{
		sum += (gdouble) x[2u * i] * x[2u * i] + (gdouble) x[2u * i + 1u] * x[2u * i + 1u];
		if (i >= window)
			sum -= (gdouble) x[2u * (i - window)] * x[2u * (i - window)]
			       + (gdouble) x[2u * (i - window) + 1u] * x[2u * (i - window) + 1u];
		most = MAX (most, sum);
	}
	return 10.0 * log10 (most / (2u * window) / 4e-10);
}

/* Writes clips with the gain that suits the loudest of them. */
static gboolean
write_clips (GArray      *clips,
             const gchar *directory)
{
	gfloat   peak = 1e-9f;
	gdouble  first = 0.0;
	gboolean fine = TRUE;
	guint    i;
	guint    k;

	for (i = 0; i < clips->len; i++)
	{
		const Clip *clip = &g_array_index (clips, Clip, i);

		for (k = 0; k < 2u * clip->frames; k++)
			peak = MAX (peak, fabsf (clip->samples[k]));
	}
	g_print ("one gain: a sample of 1 is %.1f dB\n", 20.0 * log10 (peak / 0.89 / 20e-6));
	for (i = 0; i < clips->len; i++)
	{
		const Clip             *clip = &g_array_index (clips, Clip, i);
		g_autofree gfloat      *scaled = g_new (gfloat, 2u * clip->frames);
		g_autofree gchar       *file = g_strconcat (clip->name, ".wav", NULL);
		g_autofree gchar       *path = g_build_filename (directory, file, NULL);
		g_autoptr(LrgWaveData)  wave = NULL;
		const gdouble           loud = loudest (clip->samples, clip->frames);

		for (k = 0; k < 2u * clip->frames; k++)
			scaled[k] = clip->samples[k] * 0.89f / peak;
		wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) scaled, (gsize) clip->frames * 2u * sizeof (gfloat));
		if (wave == NULL || !lrg_wave_data_export_wav (wave, path, NULL))
		{
			g_printerr ("air-sound: cannot write %s\n", path);
			fine = FALSE;
		}
		if (i == 0)
			first = loud;
		g_print ("  %-34s %6.1f dB in its loudest 50 ms (%+.1f)\n", clip->name, loud, loud - first);
	}
	return fine;
}

/* One shot, heard from one place. */
static void
hear_shot (Place        *place,
           const gfloat *from,
           const Spot   *ear,
           const gchar  *prefix,
           gfloat        seconds,
           GArray       *clips)
{
	g_autoptr(LrgAirSound) sound = quiet_sound (place);
	g_autofree gfloat     *shot = NULL;
	const gfloat           nothing[1] = { 0.0f };
	Clip                   clip;
	guint                  n;

	shot = make_shot (&n);
	clip.frames = (guint) (seconds * RATE);
	clip.samples = g_new0 (gfloat, 2u * clip.frames);
	clip.name = g_strconcat (prefix, ear->name, NULL);
	lrg_air_sound_set_listener (sound, ear->at, ear->look, NULL);
	/* the response is faded in before the shot falls */
	lrg_air_sound_play (sound, nothing, 1, FALSE, from);
	lrg_air_sound_update (sound);
	lrg_air_sound_render_pressure (sound, clip.samples, 4096, 2);
	memset (clip.samples, 0, 2u * 4096u * sizeof (gfloat));
	lrg_air_sound_play (sound, shot, n, FALSE, from);
	lrg_air_sound_update (sound);
	lrg_air_sound_render_pressure (sound, clip.samples, clip.frames, 2);
	g_array_append_val (clips, clip);
}

/* A shot every second and a half while the listener walks away. */
static void
hear_walk (Place       *place,
           const gchar *name,
           GArray      *clips)
{
	g_autoptr(LrgAirSound) sound = quiet_sound (place);
	g_autofree gfloat     *shot = NULL;
	const guint            frames = 14u * 60u;
	Clip                   clip;
	guint                  n;
	guint                  i;

	shot = make_shot (&n);
	clip.frames = frames * FRAME;
	clip.samples = g_new0 (gfloat, 2u * clip.frames);
	clip.name = g_strdup (name);
	for (i = 0; i < frames; i++)
	{
		gfloat at[3];
		gfloat ahead[3];

		along (walk, G_N_ELEMENTS (walk), MAX ((gfloat) i / 60.0f - 1.0f, 0.0f) * 1.3f, at, ahead);
		lrg_air_sound_set_listener (sound, at, ahead, NULL);
		if (i % 90u == 30u)
			lrg_air_sound_play (sound, shot, n, FALSE, bathroom);
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, clip.samples + (gsize) i * 2u * FRAME, FRAME, 2);
	}
	g_array_append_val (clips, clip);
}

/* Somebody talks in room A; the listener walks past the door and round the
 * corner. */
static void
hear_voice (Place  *place,
            GArray *clips)
{
	g_autoptr(LrgAirSound) sound = quiet_sound (place);
	static const gfloat    way[][3] = { { 6.2f, 1.6f, 7.4f }, { 6.45f, 1.6f, 6.2f }, { 6.5f, 1.6f, 5.0f }, { 7.2f, 1.6f, 4.8f },
		                                { 12.6f, 1.6f, 4.8f }, { 13.2f, 1.6f, 4.2f }, { 13.2f, 1.6f, 1.6f } };
	const gfloat           talker[3] = { 5.4f, 1.55f, 8.3f };
	const gfloat           toward[3] = { 0.6f, 0.0f, -0.8f };
	const guint            frames = 15u * 60u;
	g_autofree gfloat     *voice = make_voice (frames * FRAME);
	gfloat                 table[LRG_AIR_N_BANDS * LRG_AIR_N_ANGLES];
	Clip                   clip;
	guint                  id = 0;
	guint                  i;

	mouth (table);
	clip.frames = frames * FRAME;
	clip.samples = g_new0 (gfloat, 2u * clip.frames);
	clip.name = g_strdup ("home-voice-walked-away-from");
	for (i = 0; i < frames; i++)
	{
		gfloat at[3];
		gfloat ahead[3];

		along (way, G_N_ELEMENTS (way), MAX ((gfloat) i / 60.0f - 2.0f, 0.0f) * 1.0f, at, ahead);
		lrg_air_sound_set_listener (sound, at, ahead, NULL);
		if (i == 0)
		{
			id = lrg_air_sound_play (sound, voice, clip.frames, FALSE, talker);
			lrg_air_sound_set_directivity (sound, id, table);
			lrg_air_sound_move (sound, id, talker, toward);
		}
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, clip.samples + (gsize) i * 2u * FRAME, FRAME, 2);
	}
	g_array_append_val (clips, clip);
}

/* Steps come from round the corner, along the corridor, into room A, where the
 * listener stands. */
static void
hear_steps (Place  *place,
            GArray *clips)
{
	g_autoptr(LrgAirSound) sound = quiet_sound (place);
	static const gfloat    way[][3] = { { 13.2f, 0.1f, 1.4f }, { 13.2f, 0.1f, 4.2f }, { 12.6f, 0.1f, 4.8f }, { 7.0f, 0.1f, 4.8f },
		                                { 6.5f, 0.1f, 5.2f }, { 6.4f, 0.1f, 7.2f } };
	const gfloat           listener[3] = { 5.4f, 1.6f, 8.6f };
	const gfloat           look[3] = { 0.3f, 0.0f, -1.0f };
	const guint            frames = 13u * 60u;
	Clip                   clip;
	guint                  i;

	clip.frames = frames * FRAME;
	clip.samples = g_new0 (gfloat, 2u * clip.frames);
	clip.name = g_strdup ("home-steps-coming");
	lrg_air_sound_set_listener (sound, listener, look, NULL);
	for (i = 0; i < frames; i++)
	{
		if (i % 34u == 10u && i / 34u < 19u)
		{
			gfloat            at[3];
			guint             n;
			g_autofree gfloat *step = make_thump (75.0 + 7.0 * (i / 34u % 2u), 0.12, 62.0f, i, &n);

			along (way, G_N_ELEMENTS (way), 0.68f * (gfloat) (i / 34u), at, NULL);
			lrg_air_sound_play (sound, step, n, FALSE, at);
		}
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, clip.samples + (gsize) i * 2u * FRAME, FRAME, 2);
	}
	g_array_append_val (clips, clip);
}

/* The leaf of the bathroom, @shut 0 .. 1, about its hinge. */
static void
turn_door (Place  *place,
           gfloat  shut)
{
	LrgEntity3D *door = lrg_world3d_find_by_name (place->world, "Bathroom door");
	const gfloat angle = 0.5f * (gfloat) G_PI * shut;
	const gfloat hinge[2] = { 2.79f, 5.62f };
	/* open it points to -z, shut to +x */
	const gfloat half = 0.41f;
	const gfloat at[3] = { hinge[0] + half * sinf (angle), 1.03f, hinge[1] + 0.02f * shut - half * cosf (angle) };
	const gfloat turn[3] = { 0.0f, -angle, 0.0f };

	lrg_entity3d_set_position (door, at);
	lrg_entity3d_set_rotation_euler (door, turn);
	lrg_air_grid_sync_world (place->grid, place->world);
	lrg_air_grid_update (place->grid);
}

/* Somebody talks in the bathroom, and the door shuts. */
static void
hear_door (Place         *place,
           LrgGpuCompute *compute,
           GArray        *clips)
{
	g_autoptr(LrgAirSound) sound = quiet_sound (place);
	const gfloat           talker[3] = { 3.4f, 1.55f, 6.7f };
	const gfloat           toward[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat           listener[3] = { 5.6f, 1.6f, 4.8f };
	const gfloat           look[3] = { -1.0f, 0.0f, 0.2f };
	const gfloat           lock[3] = { 3.5f, 1.0f, 5.6f };
	const guint            frames = 11u * 60u;
	g_autofree gfloat     *voice = make_voice (frames * FRAME);
	gfloat                 table[LRG_AIR_N_BANDS * LRG_AIR_N_ANGLES];
	Clip                   clip;
	guint                  id;
	guint                  i;

	mouth (table);
	lrg_air_sound_set_live (sound, 0.25f, 0.4f, 9.0f, compute);
	clip.frames = frames * FRAME;
	clip.samples = g_new0 (gfloat, 2u * clip.frames);
	clip.name = g_strdup ("home-door-shuts-and-opens");
	lrg_air_sound_set_listener (sound, listener, look, NULL);
	id = lrg_air_sound_play (sound, voice, clip.frames, FALSE, talker);
	lrg_air_sound_set_directivity (sound, id, table);
	lrg_air_sound_move (sound, id, talker, toward);
	for (i = 0; i < frames; i++)
	{
		const gfloat t = (gfloat) i / 60.0f;
		const gfloat shut = t < 3.0f ? 0.0f : t < 3.7f ? (t - 3.0f) / 0.7f : t < 7.5f ? 1.0f : t < 8.4f ? 1.0f - (t - 7.5f) / 0.9f : 0.0f;

		if (i > 0 && ((t >= 3.0f && t < 3.75f) || (t >= 7.5f && t < 8.5f)))
			turn_door (place, shut);
		if (i == 222u)
		{
			guint              n;
			g_autofree gfloat *thud = make_thump (95.0, 0.25, 78.0f, 3, &n);

			lrg_air_sound_play (sound, thud, n, FALSE, lock);
		}
		lrg_air_sound_update (sound);
		lrg_air_sound_render_pressure (sound, clip.samples + (gsize) i * 2u * FRAME, FRAME, 2);
	}
	g_array_append_val (clips, clip);
}

/* ==========================================================================
 * What to do
 * ========================================================================== */

static gboolean
tell (guint    done,
      guint    total,
      gpointer user_data)
{
	const gint64 *until = user_data;

	g_print ("\r%u of %u places", done, total);
	if (done == total)
		g_print ("\n");
	return *until == 0 || g_get_monotonic_time () < *until;
}

/* All places of the furnished flat.  What is in the file already is kept, so
 * a bake with a time limit goes on where the last one stopped. */
static gboolean
bake (const gchar   *data,
      const gchar   *file,
      gfloat         cell,
      gint           seconds,
      LrgGpuCompute *compute)
{
	g_auto(GStrv)     none = NULL;
	g_autoptr(GError) error = NULL;
	Place             place;
	gint64            until = seconds > 0 ? g_get_monotonic_time () + (gint64) seconds * G_USEC_PER_SEC : 0;
	gboolean          done;

	if (!place_load (&place, data, &flat, cell, &error))
	{
		g_printerr ("air-sound: %s\n", error->message);
		return FALSE;
	}
	if (g_file_test (file, G_FILE_TEST_EXISTS))
	{
		LrgAirResponses *before = lrg_air_responses_load (file, &error);

		if (before == NULL)
		{
			g_printerr ("air-sound: %s\n", error->message);
			place_clear (&place);
			return FALSE;
		}
		g_object_unref (place.responses);
		place.responses = before;
	}
	else
		(void) lrg_air_responses_add_places (place.responses, place.snap, NULL, 0.0f, 0.0f);
	done = lrg_air_responses_bake (place.responses, place.snap, 0, 0.8f, 0.0f, LRG_AIR_BACKEND_AUTO, compute, tell, &until, &error);
	if (!done)
		g_print ("\n%s\n", error->message);
	g_clear_error (&error);
	if (!lrg_air_responses_save (place.responses, file, &error))
	{
		g_printerr ("air-sound: %s\n", error->message);
		done = FALSE;
	}
	g_print ("%u places, %u responses, %.1f MiB: %s\n", lrg_air_responses_get_n_places (place.responses),
	         lrg_air_responses_get_n_pairs (place.responses), (gdouble) lrg_air_responses_get_memory (place.responses) / 1048576.0, file);
	place_clear (&place);
	return done;
}

/* Any level that has an air-sound3d component. */
static gboolean
bake_level (const gchar   *path,
            const gchar   *file,
            gint           seconds,
            LrgGpuCompute *compute)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = lrg_level_load_world3d (path, world, &error);
	gint64                until = seconds > 0 ? g_get_monotonic_time () + (gint64) seconds * G_USEC_PER_SEC : 0;
	LrgAirSoundComponent *air;
	LrgAirResponses      *responses;

	if (level == NULL)
	{
		g_printerr ("air-sound: %s\n", error->message);
		return FALSE;
	}
	air = lrg_air_sound_component_find (world);
	if (air == NULL)
	{
		g_printerr ("air-sound: %s has no air-sound3d component\n", path);
		return FALSE;
	}
	/* it is not played meanwhile */
	g_object_set (air, "live-cell", 0.0f, NULL);
	if (!lrg_air_sound_component_bake (air, file, 0, 0.8f, LRG_AIR_BACKEND_AUTO, compute, tell, &until, &error))
	{
		g_print ("\n%s\n", error->message);
		return FALSE;
	}
	responses = lrg_air_sound_get_responses (lrg_air_sound_component_get_sound (air));
	g_print ("%u places, %u responses, %.1f MiB: %s\n", lrg_air_responses_get_n_places (responses), lrg_air_responses_get_n_pairs (responses),
	         (gdouble) lrg_air_responses_get_memory (responses) / 1048576.0, file);
	return TRUE;
}

/* The shots: one run from the pistol gives every listener. */
static gboolean
shots (const gchar   *data,
       const gchar   *out,
       LrgGpuCompute *compute)
{
	static const struct
	{
		const Level *level;
		const gchar *prefix;
		gboolean     is_hall;
	} places[] = {
		{ &flat, "shot-flat-furnished-", FALSE },
		{ &bare_flat, "shot-flat-bare-", FALSE },
		{ &hall, "shot-hall-furnished-", TRUE },
		{ &bare_hall, "shot-hall-bare-", TRUE }
	};
	g_autoptr(GArray) clips = clips_new ();
	guint             p;
	guint             i;

	for (p = 0; p < G_N_ELEMENTS (places); p++)
	{
		g_autoptr(GError) error = NULL;
		const Spot       *ears = places[p].is_hall ? hall_ears : flat_ears;
		const guint       n = places[p].is_hall ? G_N_ELEMENTS (hall_ears) : G_N_ELEMENTS (flat_ears);
		Place             place;

		if (!place_load (&place, data, places[p].level, 0.125f, &error))
		{
			g_printerr ("air-sound: %s\n", error->message);
			return FALSE;
		}
		lrg_air_responses_add_place (place.responses, places[p].is_hall ? stage : bathroom);
		for (i = 0; i < n; i++)
			lrg_air_responses_add_place (place.responses, ears[i].at);
		for (i = 0; i < 17 && !places[p].is_hall; i++)
		{
			gfloat at[3];

			along (walk, G_N_ELEMENTS (walk), 0.9f * (gfloat) i, at, NULL);
			lrg_air_responses_add_place (place.responses, at);
		}
		/* the hall on cells of 25 cm: it is ten times as large */
		if (!measure (&place, places[p].is_hall ? 1 : 0, places[p].is_hall ? 1.5f : 1.0f, compute))
			return FALSE;
		for (i = 0; i < n; i++)
			hear_shot (&place, places[p].is_hall ? stage : bathroom, &ears[i], places[p].prefix, places[p].is_hall ? 3.0f : 1.6f, clips);
		if (p == 0)
			hear_walk (&place, "shot-flat-furnished-7-walking-away", clips);
		place_clear (&place);
	}
	return write_clips (clips, out);
}

static gboolean
home (const gchar   *data,
      const gchar   *out,
      const gchar   *file,
      LrgGpuCompute *compute)
{
	g_autoptr(GArray) clips = clips_new ();
	g_autoptr(GError) error = NULL;
	Place             place;

	if (!place_load (&place, data, &flat, 0.125f, &error))
	{
		g_printerr ("air-sound: %s\n", error->message);
		return FALSE;
	}
	if (file != NULL)
	{
		LrgAirResponses *baked = lrg_air_responses_load (file, &error);

		if (baked == NULL)
		{
			g_printerr ("air-sound: %s\n", error->message);
			place_clear (&place);
			return FALSE;
		}
		g_object_unref (place.responses);
		place.responses = baked;
	}
	else
	{
		(void) lrg_air_responses_add_places (place.responses, place.snap, NULL, 0.0f, 0.0f);
		if (!lrg_air_responses_bake (place.responses, place.snap, 1, 0.5f, 0.0f, LRG_AIR_BACKEND_AUTO, compute, NULL, NULL, &error))
			g_printerr ("air-sound: %s\n", error->message);
	}
	hear_voice (&place, clips);
	hear_steps (&place, clips);
	hear_door (&place, compute, clips);
	place_clear (&place);
	return write_clips (clips, out);
}

/* |H|^2 in each octave, decibels, by the sum over its frequencies. */
static void
octaves (const gfloat *x,
         guint         n,
         gdouble      *out)
{
	guint b;

	for (b = 0; b < LRG_AIR_N_BANDS; b++)
	{
		const gdouble f = lrg_air_band_frequency (b);
		const guint   lines = 160;
		gdouble       sum = 0.0;
		guint         i;

		for (i = 0; i < lines; i++)
		{
			/* a line of Goertzel's */
			const gdouble w = 2.0 * G_PI * f * (0.70711 + (i + 0.5) / lines * 0.70711) / RATE;
			const gdouble turn = 2.0 * cos (w);
			gdouble       s1 = 0.0;
			gdouble       s2 = 0.0;
			guint         k;

			for (k = 0; k < n; k++)
			{
				const gdouble s0 = x[k] + turn * s1 - s2;

				s2 = s1;
				s1 = s0;
			}
			sum += s1 * s1 + s2 * s2 - turn * s1 * s2;
		}
		out[b] = 10.0 * log10 (sum / lines + 1e-30);
	}
}

/* The same shot worked out in four ways, from none to 6.25 cm. */
static gboolean
compare (const gchar   *data,
         LrgGpuCompute *compute)
{
	static const struct
	{
		const gchar *name;
		gfloat       cell;
		guint        level;
	} ways[4] = { { "exact, 6.25 cm", 0.0625f, 0 }, { "fine, 12.5 cm", 0.125f, 0 }, { "live, 25 cm", 0.125f, 1 }, { "paths alone", 0.125f, 9 } };
	gdouble levels[4][G_N_ELEMENTS (flat_ears)][LRG_AIR_N_BANDS];
	guint   w;
	guint   i;
	guint   b;

	for (w = 0; w < 4; w++)
	{
		g_autoptr(GError) error = NULL;
		Place             place;
		gint64            start;

		if (!place_load (&place, data, &flat, ways[w].cell, &error))
		{
			g_printerr ("air-sound: %s\n", error->message);
			return FALSE;
		}
		lrg_air_responses_add_place (place.responses, bathroom);
		for (i = 0; i < G_N_ELEMENTS (flat_ears); i++)
			lrg_air_responses_add_place (place.responses, flat_ears[i].at);
		start = g_get_monotonic_time ();
		if (ways[w].level < LRG_AIR_N_LEVELS && !measure (&place, ways[w].level, 0.8f, compute))
			return FALSE;
		g_print ("%s: %.2f s for %u responses\n", ways[w].name, (gdouble) (g_get_monotonic_time () - start) * 1e-6,
		         lrg_air_responses_get_n_pairs (place.responses));
		for (i = 0; i < G_N_ELEMENTS (flat_ears); i++)
		{
			g_autoptr(LrgAirPaths) paths = lrg_air_paths_new (place.snap);
			g_autofree gfloat     *x = NULL;
			guint                  n;

			lrg_air_paths_set_listener (paths, flat_ears[i].at, 60.0f);
			x = lrg_air_responses_make_response (place.responses, paths, bathroom, RATE, 0.8f, &n, NULL);
			octaves (x, n, levels[w][i]);
			g_print ("  %-20s", flat_ears[i].name);
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				g_print (" %6.1f", levels[w][i][b]);
			if (w > 0)
			{
				g_print ("  |");
				for (b = 0; b < LRG_AIR_N_BANDS; b++)
					g_print (" %+5.1f", levels[w][i][b] - levels[0][i][b]);
			}
			g_print ("\n");
		}
		if (w > 0)
		{
			g_print ("  off by, on average  ");
			for (b = 0; b < LRG_AIR_N_BANDS; b++)
			{
				gdouble sum = 0.0;

				for (i = 0; i < G_N_ELEMENTS (flat_ears); i++)
					sum += fabs (levels[w][i][b] - levels[0][i][b]) / G_N_ELEMENTS (flat_ears);
				g_print (" %5.1f ", sum);
			}
			g_print ("\n");
		}
		place_clear (&place);
	}
	return TRUE;
}

/* The octaves above the waves that are kept are a rule.  This is what it is
 * held against: waves on cells fine enough for each of three of them, with walls
 * that swallow in every octave what the table gives for that one, so that the
 * one curve the solver has for a wall is right. */
static gboolean
finer (const gchar   *data,
       LrgGpuCompute *compute)
{
	static const struct
	{
		guint  band;
		gfloat cell;
		gfloat seconds;
	} runs[] = { { 3, 0.0625f, 0.4f }, { 4, 0.03125f, 0.4f }, { 5, 0.02f, 0.13f } };
	static const gfloat ears[][3] = {
		{ 2.5f, 1.6f, 6.1f }, { 2.2f, 1.6f, 7.2f }, { 2.7f, 1.2f, 6.6f }, { 6.4f, 1.6f, 4.8f }, { 11.2f, 1.6f, 4.8f },
		{ 5.6f, 1.4f, 5.0f }, { 7.2f, 1.7f, 4.6f }, { 10.2f, 1.4f, 4.6f }, { 12.2f, 1.7f, 5.0f }, { 8.8f, 1.6f, 4.8f },
		{ 13.2f, 1.6f, 1.6f }, { 13.0f, 1.4f, 2.4f }, { 12.9f, 1.5f, 3.2f }, { 5.6f, 1.6f, 8.4f }, { 4.8f, 1.4f, 7.6f }
	};
	/* the rooms of the flat and little else */
	const Level inside = { flat.file, { 1.9f, -0.2f, -0.2f }, { 12.3f, 2.9f, 9.9f } };
	guint       r;

	for (r = 0; r < G_N_ELEMENTS (runs); r++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgAirWave) wave = NULL;
		g_autofree gfloat    *click = NULL;
		const gdouble         f = lrg_air_band_frequency (runs[r].band);
		LrgAirMaterial       *material;
		gdouble               fades;
		gdouble               rate;
		Place                 place;
		gint                  listeners[G_N_ELEMENTS (ears)];
		guint                 n_click;
		guint                 delay;
		guint                 i;
		guint                 b;

		if (!place_load (&place, data, &inside, runs[r].cell, &error))
		{
			g_printerr ("air-sound: %s\n", error->message);
			return FALSE;
		}
		for (i = 1; (material = lrg_air_snapshot_get_material (place.snap, i)) != NULL; i++)
		{
			gfloat takes[LRG_AIR_N_BANDS];

			for (b = 0; b < LRG_AIR_N_BANDS; b++)
				takes[b] = lrg_air_material_get_absorption (material, runs[r].band);
			lrg_air_material_set_absorption (material, takes);
		}
		wave = lrg_air_wave_new (place.snap, 0, NULL, NULL, 343.2f, LRG_AIR_BACKEND_AUTO, compute, &error);
		if (wave == NULL)
		{
			g_printerr ("air-sound: %s\n", error->message);
			place_clear (&place);
			return FALSE;
		}
		rate = lrg_air_wave_get_rate (wave);
		click = lrg_air_wave_make_impulse (wave, 1.6f * lrg_air_wave_get_max_frequency (wave), &n_click, &delay);
		(void) lrg_air_wave_play (wave, bathroom, click, n_click);
		for (i = 0; i < G_N_ELEMENTS (ears); i++)
			listeners[i] = lrg_air_wave_add_listener (wave, ears[i]);
		lrg_air_wave_run (wave, (guint) (runs[r].seconds * rate));
		g_print ("%.0f Hz, cells of %.4g cm:", f, 100.0 * runs[r].cell);
		/* the air is not in the waves */
		fades = lrg_air_attenuation ((gfloat) f, 293.15f, 0.5f, 101325.0f) * 0.115129 * 343.2 / rate;
		for (i = 0; i < G_N_ELEMENTS (ears); i++)
		{
			const guint   lines = 160;
			const gfloat *x;
			gdouble       sum = 0.0;
			guint         n;
			guint         l;
			guint         k;

			x = lrg_air_wave_get_recording (wave, (guint) listeners[i], TRUE, &n);
			for (l = 0; l < lines && x != NULL; l++)
			{
				const gdouble w = 2.0 * G_PI * f * (0.70711 + (l + 0.5) / lines * 0.70711) / rate;
				gdouble       heard[2] = { 0.0, 0.0 };
				gdouble       given[2] = { 0.0, 0.0 };

				for (k = 0; k < n; k++)
				{
					const gdouble v = x[k] * exp (-fades * (k > delay ? k - delay : 0));

					heard[0] += v * cos (w * k);
					heard[1] += v * sin (w * k);
				}
				for (k = 0; k < n_click; k++)
				{
					given[0] += click[k] * cos (w * k);
					given[1] += click[k] * sin (w * k);
				}
				sum += (heard[0] * heard[0] + heard[1] * heard[1]) / (given[0] * given[0] + given[1] * given[1]) / lines;
			}
			g_print (" %.1f", 10.0 * log10 (sum + 1e-30));
		}
		g_print ("\n");
		place_clear (&place);
	}
	return TRUE;
}

static gboolean
bench (const gchar   *data,
       LrgGpuCompute *compute)
{
	static const guint counts[3][2] = { { 1, 8 }, { 8, 8 }, { 32, 8 } };
	g_autofree gfloat *noise = g_new (gfloat, RATE);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (3);
	g_autoptr(GError)  error = NULL;
	Place              place;
	gfloat             out[2 * 256];
	gint64             start;
	guint              c;
	guint              i;

	if (!place_load (&place, data, &flat, 0.125f, &error))
	{
		g_printerr ("air-sound: %s\n", error->message);
		return FALSE;
	}
	for (i = 0; i < RATE; i++)
		noise[i] = (gfloat) g_rand_double_range (rand, -0.1, 0.1);
	(void) lrg_air_responses_add_places (place.responses, place.snap, NULL, 0.0f, 0.0f);
	for (i = 0; i < 4; i++)
	{
		const guint level = i < 2 ? 1 : 2;

		start = g_get_monotonic_time ();
		if (!lrg_air_responses_measure (place.responses, place.snap, level, 0, 0.5f, 12.0f, i % 2u ? LRG_AIR_BACKEND_CPU : LRG_AIR_BACKEND_AUTO,
		                                compute, NULL))
			return FALSE;
		g_print ("a run of 0.5 s, cells of %.0f cm, %s: %.0f ms\n", 100.0 * (gdouble) lrg_air_snapshot_get_cell_size (place.snap, level),
		         i % 2u || compute == NULL ? "processor" : "graphics card", (gdouble) (g_get_monotonic_time () - start) / 1000.0);
	}
	for (i = 0; i < 2; i++)
		for (c = 0; c < G_N_ELEMENTS (counts); c++)
		{
			g_autoptr(LrgAirSound) sound = quiet_sound (&place);
			const guint            n = lrg_air_responses_get_n_places (place.responses);
			gfloat                 listener[3] = { 8.0f, 1.6f, 4.8f };
			gdouble                mean;
			gdouble                worst;
			gint64                 planning = 0;
			guint                  k;

			lrg_air_sound_set_max_responses (sound, counts[c][1]);
			lrg_air_sound_set_listener (sound, listener, NULL, NULL);
			for (k = 0; k < counts[c][0]; k++)
			{
				gfloat at[3];

				lrg_air_responses_get_place (place.responses, k * 7u % n, at);
				lrg_air_sound_play (sound, noise, RATE, TRUE, at);
			}
			lrg_air_sound_update (sound);
			for (k = 0; k < 100; k++)
				lrg_air_sound_render_pressure (sound, out, 256, 2);
			lrg_air_sound_get_load (sound, NULL, NULL);
			for (k = 0; k < 400; k++)
			{
				if (i == 1 && k % 3u == 0)
				{
					listener[0] = 8.0f + 1.4f * (gfloat) k * 256.0f / (gfloat) RATE;
					lrg_air_sound_set_listener (sound, listener, NULL, NULL);
					start = g_get_monotonic_time ();
					lrg_air_sound_update (sound);
					planning += g_get_monotonic_time () - start;
				}
				lrg_air_sound_render_pressure (sound, out, 256, 2);
			}
			lrg_air_sound_get_load (sound, &mean, &worst);
			g_print ("%2u sounds, %2u responses, %s: %.0f us of a block of 5333, %.0f at worst", counts[c][0], counts[c][1],
			         i == 0 ? "still  " : "walking", mean, worst);
			if (i == 1)
				g_print (", planner %.1f ms a frame", (gdouble) planning / 134.0 / 1000.0);
			g_print ("\n");
		}
	place_clear (&place);
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	static gchar             *out = NULL;
	static gchar             *data = NULL;
	static gchar             *file = NULL;
	static gchar             *baked = NULL;
	static gchar             *level = NULL;
	static gchar             *only = NULL;
	static gdouble            cell = 0.125;
	static gint               seconds = 0;
	static gboolean           comparing = FALSE;
	static gboolean           costs = FALSE;
	static gboolean           fine_waves = FALSE;
	static gboolean           cpu = FALSE;
	static gboolean           license = FALSE;
	const GOptionEntry        entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &out, "Render the scenes to DIR", "DIR" },
		{ "only", 0, 0, G_OPTION_ARG_STRING, &only, "Only the scenes \"shot\" or \"home\"", "SCENES" },
		{ "responses", 'r', 0, G_OPTION_ARG_FILENAME, &baked, "Use baked responses for \"home\"", "FILE" },
		{ "bake", 'k', 0, G_OPTION_ARG_FILENAME, &file, "Work out the responses of the furnished flat; goes on with FILE", "FILE" },
		{ "level", 'l', 0, G_OPTION_ARG_FILENAME, &level, "Bake this level, which has an air-sound3d component", "LEVEL" },
		{ "cell", 0, 0, G_OPTION_ARG_DOUBLE, &cell, "Cells of the bake in metres (0.125)", "M" },
		{ "seconds", 0, 0, G_OPTION_ARG_INT, &seconds, "Stop the bake after that long", "S" },
		{ "compare", 'c', 0, G_OPTION_ARG_NONE, &comparing, "Hold live responses against exact ones", NULL },
		{ "finer", 'f', 0, G_OPTION_ARG_NONE, &fine_waves, "Work out what the rule above the waves is held against (minutes on a graphics card)", NULL },
		{ "bench", 'b', 0, G_OPTION_ARG_NONE, &costs, "Measure what it costs", NULL },
		{ "cpu", 0, 0, G_OPTION_ARG_NONE, &cpu, "Use the processor only", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Directory of the levels", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license and exit", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- sound that travels through a level");
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGpuCompute)  compute = NULL;
	gboolean                  fine = TRUE;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  air-sound --bake /tmp/flat.rair --seconds 50\n"
		"  air-sound --level my.rlevel --bake my.rair\n"
		"  air-sound --out /tmp/sounds --responses /tmp/flat.rair\n"
		"  air-sound --compare\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-sound: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (out == NULL && file == NULL && !comparing && !costs && !fine_waves)
	{
		g_autofree gchar *help = g_option_context_get_help (context, TRUE, NULL);

		g_print ("%s", help);
		return 0;
	}
	SetTraceLogLevel (LOG_WARNING);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (data == NULL)
		data = g_strdup (g_file_test ("data/air", G_FILE_TEST_IS_DIR) ? "data/air" : "examples/data/air");
	if (!cpu)
	{
		compute = lrg_gpu_compute_new_windowless (NULL);
		if (compute != NULL && lrg_gpu_compute_is_software (compute))
			g_clear_object (&compute);
	}
	if (file != NULL)
		fine = level != NULL ? bake_level (level, file, seconds, compute) : bake (data, file, (gfloat) cell, seconds, compute);
	if (out != NULL)
	{
		g_mkdir_with_parents (out, 0755);
		if (only == NULL || strcmp (only, "shot") == 0)
			fine = shots (data, out, compute) && fine;
		if (only == NULL || strcmp (only, "home") == 0)
			fine = home (data, out, baked, compute) && fine;
	}
	if (comparing)
		fine = compare (data, compute) && fine;
	if (fine_waves)
		fine = finer (data, compute) && fine;
	if (costs)
		fine = bench (data, compute) && fine;
	return fine ? 0 : 1;
}
