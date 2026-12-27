/* binaural-demo.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A drone flies around a head that was measured (LrgAirSound with
 * LRG_AIR_EARS_BINAURAL): once around, over the top, up and down in front, and
 * to and fro behind.  Put on headphones, not speakers.
 *
 * It plays in a window that shows where the drone is, or writes a WAV file, with
 * the measured head or the ball that the engine had before, to compare.
 *
 * Keys: B the other ears, H the next head, left and right turn the head, Space
 * holds the drone, R starts again, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"binaural-demo - libregnum binaural sound example\n"
	"Copyright (C) 2026 Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define RATE       (48000u)
#define FRAME      (800u)            /* samples in a sixtieth of a second */
#define FAR_OFF    (2.0)             /* m from the head to the drone */
#define EAR_HEIGHT (1.6f)
#define SOUND_LONG (4u * RATE)       /* what the drone's sound repeats after */

/* ==========================================================================
 * The flight
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	gdouble      lasts;           /* s */
} Leg;

static const Leg legs[] = {
	{ "around: front, right, back, left", 12.0 },
	{ "over the top: front, above, back", 8.0 },
	{ "in front: up and down", 8.0 },
	{ "behind: left and right", 6.0 },
};

static gdouble
flight_time (void)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (legs); i++)
		sum += legs[i].lasts;
	return sum;
}

/* Where the drone is after @t seconds, from the middle of the head: x to the
 * right, y up, z to the back.  Returns the leg it is on. */
static guint
fly (gdouble t,
     gfloat *at)
{
	gdouble along;             /* 0 .. 1 of the leg */
	gdouble a;
	gdouble v[3] = { 0.0, 0.0, 0.0 };
	guint   leg;

	t = fmod (t, flight_time ());
	for (leg = 0; leg + 1 < G_N_ELEMENTS (legs) && t >= legs[leg].lasts; leg++)
		t -= legs[leg].lasts;
	along = t / legs[leg].lasts;
	switch (leg)
	{
	case 0:
		a = 2.0 * G_PI * along;
		v[0] = sin (a);
		v[2] = -cos (a);
		break;
	case 1:
		/* there and back again, so that the next begins in front */
		a = 0.5 * G_PI * (1.0 - cos (2.0 * G_PI * along));
		v[1] = sin (a);
		v[2] = -cos (a);
		break;
	case 2:
		/* 50 degrees up, then as many down */
		a = 50.0 * G_PI / 180.0 * sin (2.0 * G_PI * along);
		v[1] = sin (a);
		v[2] = -cos (a);
		break;
	default:
		a = 60.0 * G_PI / 180.0 * sin (2.0 * G_PI * along);
		v[0] = sin (a);
		v[2] = cos (a);
		break;
	}
	at[0] = (gfloat) (FAR_OFF * v[0]);
	at[1] = (gfloat) (FAR_OFF * v[1]) + EAR_HEIGHT;
	at[2] = (gfloat) (FAR_OFF * v[2]);
	return leg;
}

/* Four rotors: a hum with its harmonics, and air that is chopped by the blades.
 * An ear needs high notes to tell above from below, and this has them.  It is
 * the same after SOUND_LONG samples, without a seam: every tone has whole
 * periods in it, and the noise is faded into itself. */
static void
make_drone (gfloat *x)
{
	g_autoptr(GRand)   rand = g_rand_new_with_seed (11);
	g_autofree gfloat *air = g_new (gfloat, SOUND_LONG + RATE / 10u);
	const guint        seam = RATE / 10u;
	gdouble            low = 0.0;
	guint              i;
	guint              k;

	for (i = 0; i < SOUND_LONG + seam; i++)
	{
		const gdouble white = g_rand_double_range (rand, -1.0, 1.0);

		/* less of what is below 1 kHz, where the hum is */
		low += 0.12 * (white - low);
		air[i] = (gfloat) (white - 0.8 * low);
	}
	for (i = 0; i < seam; i++)
	{
		const gdouble t = (gdouble) i / seam;

		air[i] = (gfloat) (sqrt (t) * air[i] + sqrt (1.0 - t) * air[SOUND_LONG + i]);
	}
	for (i = 0; i < SOUND_LONG; i++)
	{
		const gdouble t = (gdouble) i / RATE;
		gdouble       hum = 0.0;
		gdouble       chop = 0.0;

		for (k = 0; k < 4; k++)
		{
			/* the four never turn alike */
			const gdouble f = 92.0 + 2.25 * k;
			guint         h;

			for (h = 1; h <= 12; h++)
				hum += sin (2.0 * G_PI * f * h * t + k) / h;
			chop += 0.25 * (0.5 + 0.5 * sin (2.0 * G_PI * f * t + k));
		}
		x[i] = (gfloat) (0.02 * hum + 0.3 * air[i] * (0.4 + 0.6 * chop));
	}
}

/* ==========================================================================
 * The place
 * ========================================================================== */

typedef struct
{
	LrgAirSound *sound;
	LrgAirGrid  *grid;            /* the room, or NULL in the open */
	gfloat      *drone;
	guint        id;
} Place;

/* A large room with carpet: echoes that are weak and late make a sound heard with
 * headphones seem to be outside of the head. */
static LrgAirGrid *
make_room (void)
{
	const gfloat              min[3] = { -5.0f, -1.0f, -6.0f };
	const gfloat              size[3] = { 10.0f, 7.0f, 12.0f };
	const gfloat              middle[3] = { 0.0f, 2.3f, 0.0f };
	const gfloat              inside[3] = { 4.3f, 2.5f, 5.2f };
	LrgAirGrid               *grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) wall = lrg_air_material_new ("wall");
	gfloat                    bands[LRG_AIR_N_BANDS];
	guint                     index;
	guint                     i;
	guint                     side;

	for (i = 0; i < LRG_AIR_N_BANDS; i++)
		bands[i] = 0.15f + 0.05f * (gfloat) i;
	lrg_air_material_set_absorption (wall, bands);
	lrg_air_material_set_wall_mass (wall, 100.0f);
	index = lrg_air_grid_add_material (grid, wall);
	for (i = 0; i < 3; i++)
		for (side = 0; side < 2; side++)
		{
			gfloat half[3] = { inside[0] + 0.2f, inside[1] + 0.2f, inside[2] + 0.2f };
			gfloat at[3] = { middle[0], middle[1], middle[2] };
			gfloat m[16];

			at[i] += (side == 0 ? -1.0f : 1.0f) * (inside[i] + 0.1f);
			half[i] = 0.1f;
			lrg_math3d_identity (m);
			memcpy (m + 12, at, sizeof at);
			(void) lrg_air_grid_add_box (grid, half, m, index);
		}
	lrg_air_grid_update (grid);
	return grid;
}

static void
place_init (Place       *p,
            LrgAirEars   ears,
            const gchar *head,
            gboolean     room,
            gboolean     offline)
{
	static const gfloat here[3] = { 0.0f, EAR_HEIGHT, 0.0f };
	static const gfloat ahead[3] = { 0.0f, 0.0f, -1.0f };
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat              at[3];

	p->drone = g_new (gfloat, SOUND_LONG);
	make_drone (p->drone);
	p->grid = room ? make_room () : NULL;
	p->sound = lrg_air_sound_new (RATE, 8);
	lrg_air_sound_set_offline (p->sound, offline);
	lrg_air_sound_set_grid (p->sound, p->grid);
	/* echoes, but no field that is reckoned while it plays */
	lrg_air_sound_set_live (p->sound, 0.0f, 0.5f, 20.0f, NULL);
	lrg_air_sound_set_ears (p->sound, ears);
	lrg_air_sound_set_head_name (p->sound, head);
	/* 94 dB is a full sample: the drone is 80 to 85 */
	lrg_air_sound_set_full_scale (p->sound, 94.0f);
	lrg_air_sound_set_listener (p->sound, here, ahead, up);
	(void) fly (0.0, at);
	p->id = lrg_air_sound_play (p->sound, p->drone, SOUND_LONG, TRUE, at);
}

static void
place_clear (Place *p)
{
	g_clear_object (&p->sound);
	g_clear_object (&p->grid);
	g_clear_pointer (&p->drone, g_free);
}

/* The whole flight, as what the ears hear; in samples of -1 to 1.  @legs_at, if
 * not NULL, gets the first frame of each leg. */
static gfloat *
render_flight (LrgAirEars   ears,
               const gchar *head,
               gboolean     room,
               guint       *out_frames)
{
	const guint frames = (guint) lround (flight_time () * RATE / FRAME);
	gfloat     *out = g_new0 (gfloat, 2u * FRAME * frames);
	Place       p;
	guint       i;

	place_init (&p, ears, head, room, TRUE);
	for (i = 0; i < frames; i++)
	{
		gfloat at[3];

		(void) fly ((gdouble) i * FRAME / RATE, at);
		lrg_air_sound_move (p.sound, p.id, at, NULL);
		lrg_air_sound_update (p.sound);
		lrg_air_sound_render_pressure (p.sound, out + 2u * FRAME * i, FRAME, 2);
	}
	place_clear (&p);
	*out_frames = FRAME * frames;
	return out;
}

static gboolean
write_wav (const gchar *path,
           gfloat      *out,
           guint        frames,
           GError     **error)
{
	g_autoptr(LrgWaveData) wave = NULL;
	gfloat                 peak = 1e-9f;
	guint                  i;

	for (i = 0; i < 2u * frames; i++)
		peak = MAX (peak, fabsf (out[i]));
	for (i = 0; i < 2u * frames; i++)
		out[i] *= 0.7f / peak;
	/* a tenth of a second in and out */
	for (i = 0; i < RATE / 10u; i++)
	{
		const gfloat t = (gfloat) i / (gfloat) (RATE / 10u);

		out[2u * i] *= t;
		out[2u * i + 1u] *= t;
		out[2u * (frames - 1u - i)] *= t;
		out[2u * (frames - 1u - i) + 1u] *= t;
	}
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) out, 2u * frames * sizeof (gfloat));
	return lrg_wave_data_export_wav (wave, path, error);
}

/* ==========================================================================
 * Checks
 * ========================================================================== */

/* How loud the ear @ear is from @from to @to seconds, of what is above some 3 kHz
 * only when @high. */
static gdouble
power_of (const gfloat *out,
          guint         ear,
          gdouble       from,
          gdouble       to,
          gboolean      high)
{
	const guint first = (guint) (from * RATE);
	const guint last = (guint) (to * RATE);
	gdouble     low = 0.0;
	gdouble     sum = 0.0;
	guint       i;

	for (i = first; i < last; i++)
	{
		const gdouble v = out[2u * i + ear];

		low += 0.33 * (v - low);
		sum += high ? (v - low) * (v - low) : v * v;
	}
	return sum / (last - first);
}

static gdouble
decibels (gdouble a,
          gdouble b)
{
	return 10.0 * log10 (a / b);
}

static gint
self_test (void)
{
	guint              frames[2];
	g_autofree gfloat *measured = render_flight (LRG_AIR_EARS_BINAURAL, NULL, FALSE, &frames[0]);
	g_autofree gfloat *ball = render_flight (LRG_AIR_EARS_HEADPHONES, NULL, FALSE, &frames[1]);
	gboolean           fine = TRUE;
	gdouble            right, left, back[2], up[2];
	guint              i;

	for (i = 0; i < 2u * frames[0]; i++)
		if (!isfinite (measured[i]))
			fine = FALSE;
	/* after a quarter of the round it is to the right, after three to the left */
	right = decibels (power_of (measured, 1, 2.8, 3.2, TRUE), power_of (measured, 0, 2.8, 3.2, TRUE));
	left = decibels (power_of (measured, 0, 8.8, 9.2, TRUE), power_of (measured, 1, 8.8, 9.2, TRUE));
	fine = fine && right > 6.0 && left > 6.0;
	g_print ("to the right the right ear is %.1f dB louder, to the left the left one %.1f dB\n", right, left);
	/* front against back and high against low: a ball hears neither */
	back[0] = decibels (power_of (measured, 0, 0.2, 0.4, TRUE), power_of (measured, 0, 5.9, 6.1, TRUE));
	back[1] = decibels (power_of (ball, 0, 0.2, 0.4, TRUE), power_of (ball, 0, 5.9, 6.1, TRUE));
	up[0] = decibels (power_of (measured, 0, 21.9, 22.1, TRUE), power_of (measured, 0, 25.9, 26.1, TRUE));
	up[1] = decibels (power_of (ball, 0, 21.9, 22.1, TRUE), power_of (ball, 0, 25.9, 26.1, TRUE));
	g_print ("above 3 kHz: front against back %.1f dB (a ball %.1f), 50 degrees up against down %.1f dB (a ball %.1f)\n",
	         back[0], back[1], up[0], up[1]);
	fine = fine && fabs (back[0]) > 1.0 && fabs (up[0]) > 1.0 && fabs (up[1]) < 0.5;
	g_print ("%s\n", fine ? "ok" : "FAILED");
	return fine ? 0 : 1;
}

/* ==========================================================================
 * The window
 * ========================================================================== */

#define INK    ((Color) { 205, 214, 244, 255 })
#define FAINT  ((Color) { 88, 91, 112, 255 })
#define GROUND ((Color) { 30, 30, 46, 255 })
#define PANEL  ((Color) { 24, 24, 37, 255 })
#define DRONE  ((Color) { 250, 179, 135, 255 })
#define LEFT   ((Color) { 137, 180, 250, 255 })
#define RIGHT  ((Color) { 166, 227, 161, 255 })

/* What is drawn of the last second: how loud both ears were in 10 bands. */
#define N_BANDS (10)

typedef struct
{
	gfloat level[2][N_BANDS];      /* dB, falling slowly */
	gfloat real[2 * 1024];         /* the last samples */
} Meter;

static void
meter_feed (Meter        *m,
            const gfloat *out,
            guint         frames)
{
	guint b, ear, i;

	if (frames < 1024)
	{
		memmove (m->real, m->real + 2u * frames, 2u * (1024u - frames) * sizeof (gfloat));
		memcpy (m->real + 2u * (1024u - frames), out, 2u * frames * sizeof (gfloat));
	}
	else
		memcpy (m->real, out + 2u * (frames - 1024u), sizeof m->real);
	for (ear = 0; ear < 2; ear++)
		for (b = 0; b < N_BANDS; b++)
		{
			/* 500 Hz to 14 kHz, four tones to a band */
			gdouble sum = 0.0;
			gfloat  now;
			guint   k;

			for (k = 0; k < 4; k++)
			{
				const gdouble w = 2.0 * G_PI * 500.0 * pow (2.0, (b + k * 0.25) * 0.5) / RATE;
				gdouble       re = 0.0, im = 0.0;

				for (i = 0; i < 1024; i++)
				{
					const gdouble v = m->real[2u * i + ear] * (0.5 - 0.5 * cos (2.0 * G_PI * i / 1024.0));

					re += v * cos (w * i);
					im += v * sin (w * i);
				}
				sum += (re * re + im * im) / (1024.0 * 1024.0);
			}
			now = (gfloat) (10.0 * log10 (sum + 1e-12));
			m->level[ear][b] = MAX (now, m->level[ear][b] + 0.12f * (now - m->level[ear][b]));
		}
}

/* What is played while it is played: the audio thread writes, the window reads what
 * is behind it.  A picture may be torn, a sound is not. */
#define TAPE (1u << 14)

typedef struct
{
	gfloat samples[2 * TAPE];
	gint   written;                /* frames, atomic */
} Tape;

/* The ear: pascal to samples, as lrg_air_sound_set_full_scale() with 94 dB has it
 * as long as nothing is louder. */
static void
hear (gfloat   *samples,
      guint     frames,
      guint     channels,
      guint     rate,
      gpointer  user_data)
{
	Tape       *tape = user_data;
	const guint at = (guint) g_atomic_int_get (&tape->written);
	guint       i;

	for (i = 0; i < frames * channels; i++)
		samples[i] = CLAMP (samples[i], -1.0f, 1.0f);
	for (i = 0; i < frames; i++)
	{
		tape->samples[2u * ((at + i) % TAPE)] = samples[channels * i];
		tape->samples[2u * ((at + i) % TAPE) + 1u] = samples[channels * i + channels - 1u];
	}
	g_atomic_int_set (&tape->written, (gint) (at + frames));
}

/* A head from above (@side FALSE) or from its right (@side TRUE), and the drone. */
static void
draw_view (Font          font,
           Rectangle     box,
           gboolean      side,
           const gfloat *at,
           gfloat        turned,
           gdouble       time)
{
	const Vector2 middle = { box.x + box.width * 0.5f, box.y + box.height * 0.53f };
	const gfloat  scale = box.height * 0.17f;
	const gfloat  head = box.height * 0.075f;
	gfloat        v[3];
	Vector2       nose;
	guint         i;

	DrawRectangleRounded (box, 0.04f, 8, PANEL);
	DrawTextEx (font, side ? "from the right" : "from above", (Vector2) { box.x + 28, box.y + 22 }, 30, 1, INK);
	for (i = 1; i <= 2; i++)
		DrawCircleLinesV (middle, scale * (gfloat) i, FAINT);
	/* where it was in the last second and a half */
	for (i = 45; i > 0; i--)
	{
		gfloat  was[3];
		Vector2 there;

		if (time < i / 30.0)
			continue;
		(void) fly (time - i / 30.0, was);
		there.x = middle.x + scale * (side ? -was[2] : was[0]);
		there.y = middle.y + scale * (side ? -(was[1] - EAR_HEIGHT) : was[2]);
		DrawCircleV (there, 7.0f, Fade (DRONE, 0.35f * (1.0f - (gfloat) i / 46.0f)));
	}
	/* the head: its nose, and its ears */
	if (side)
	{
		nose = (Vector2) { cosf (turned), 0.0f };
		DrawTriangle ((Vector2) { middle.x + nose.x * head * 0.9f, middle.y - head * 0.35f },
		              (Vector2) { middle.x + nose.x * head * (nose.x > 0.0f ? 0.9f : 1.35f), middle.y + head * (nose.x > 0.0f ? 0.3f : 0.2f) },
		              (Vector2) { middle.x + nose.x * head * (nose.x > 0.0f ? 1.35f : 0.9f), middle.y + head * (nose.x > 0.0f ? 0.2f : 0.3f) }, INK);
		DrawEllipse ((gint) middle.x, (gint) middle.y, head, head * 1.25f, INK);
		DrawEllipse ((gint) middle.x, (gint) middle.y, head * 0.18f, head * 0.32f, RIGHT);
		DrawTextEx (font, "front", (Vector2) { middle.x + scale * 2.0f + 50, middle.y - 12 }, 24, 1, FAINT);
		DrawTextEx (font, "up", (Vector2) { middle.x - 12, middle.y - scale * 2.0f - 68 }, 24, 1, FAINT);
	}
	else
	{
		const gfloat c = cosf (turned), s = sinf (turned);

		nose = (Vector2) { s, -c };
		DrawTriangle ((Vector2) { middle.x + nose.x * head * 1.45f, middle.y + nose.y * head * 1.45f },
		              (Vector2) { middle.x + nose.x * head * 0.9f - c * head * 0.3f, middle.y + nose.y * head * 0.9f - s * head * 0.3f },
		              (Vector2) { middle.x + nose.x * head * 0.9f + c * head * 0.3f, middle.y + nose.y * head * 0.9f + s * head * 0.3f }, INK);
		DrawCircleV ((Vector2) { middle.x - c * head, middle.y - s * head }, head * 0.25f, LEFT);
		DrawCircleV ((Vector2) { middle.x + c * head, middle.y + s * head }, head * 0.25f, RIGHT);
		DrawCircleV (middle, head, INK);
		DrawTextEx (font, "front", (Vector2) { middle.x - 26, middle.y - scale * 2.0f - 68 }, 24, 1, FAINT);
		DrawTextEx (font, "right", (Vector2) { middle.x + scale * 2.0f + 50, middle.y - 12 }, 24, 1, FAINT);
	}
	v[0] = middle.x + scale * (side ? -at[2] : at[0]);
	v[1] = middle.y + scale * (side ? -(at[1] - EAR_HEIGHT) : at[2]);
	DrawLineEx (middle, (Vector2) { v[0], v[1] }, 2.0f, Fade (DRONE, 0.5f));
	DrawCircleV ((Vector2) { v[0], v[1] }, 20.0f, DRONE);
	for (i = 0; i < 4; i++)
	{
		const gfloat a = (gfloat) (G_PI * (0.25 + 0.5 * i));

		DrawCircleLinesV ((Vector2) { v[0] + 26.0f * cosf (a), v[1] + 26.0f * sinf (a) }, 12.0f, DRONE);
	}
}

/* Both ears next to each other in every band. */
static void
draw_meter (Font         font,
            Rectangle    box,
            const Meter *m)
{
	const gfloat wide = (box.width - 56.0f) / N_BANDS;
	const gfloat foot = box.y + box.height - 56.0f;
	const gfloat tall = box.height - 140.0f;
	guint        b, ear;

	DrawRectangleRounded (box, 0.08f, 8, PANEL);
	DrawTextEx (font, "what the ears get", (Vector2) { box.x + 28, box.y + 22 }, 30, 1, INK);
	DrawTextEx (font, "left", (Vector2) { box.x + 330, box.y + 22 }, 30, 1, LEFT);
	DrawTextEx (font, "right", (Vector2) { box.x + 400, box.y + 22 }, 30, 1, RIGHT);
	for (b = 0; b < N_BANDS; b++)
	{
		const gfloat x = box.x + 28.0f + wide * (gfloat) b;
		const gfloat f = 500.0f * powf (2.0f, 0.5f * (gfloat) b + 0.19f);

		for (ear = 0; ear < 2; ear++)
		{
			/* 50 dB from the foot to the top */
			const gfloat h = tall * CLAMP ((m->level[ear][b] + 85.0f) / 50.0f, 0.0f, 1.0f);

			DrawRectangleRec ((Rectangle) { x + wide * (0.08f + 0.4f * (gfloat) ear), foot - h, wide * 0.36f, h }, ear == 0 ? LEFT : RIGHT);
		}
		DrawTextEx (font, f < 1000.0f ? TextFormat ("%.0f", f) : TextFormat ("%.1f k", f / 1000.0f),
		            (Vector2) { x + wide * 0.2f, foot + 14.0f }, 24, 1, FAINT);
	}
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgAudioMixer)  mixer = NULL;
	g_autofree gchar         *opt_out = NULL;
	g_autofree gchar         *opt_ears = NULL;
	g_autofree gchar         *opt_head = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 180;
	gboolean                  opt_open = FALSE;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	g_auto(GStrv)             heads = NULL;
	RenderTexture2D           canvas;
	Font                      font;
	LrgAirEars                ears = LRG_AIR_EARS_BINAURAL;
	Place                     place;
	Meter                     meter;
	g_autofree Tape          *tape = g_new0 (Tape, 1);
	gdouble                   time = 0.0;
	gfloat                    turned = 0.0f;
	gboolean                  held = FALSE;
	guint                     which = 0;
	guint                     frame = 0;
	GOptionEntry entries[] = {
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Write the flight to a WAV file and exit", "FILE" },
		{ "ears", 'e', 0, G_OPTION_ARG_STRING, &opt_ears, "binaural (default) or headphones, the ball of before", "EARS" },
		{ "head", 0, 0, G_OPTION_ARG_STRING, &opt_head, "A measured head by name, or a .rhrtf or SOFA file (default ku100)", "HEAD" },
		{ "open", 0, 0, G_OPTION_ARG_NONE, &opt_open, "In the open, without a room and its echoes", NULL },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot, "Save a PNG after --frames frames and exit", "FILE" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 180)", "N" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Check what the ears hear, without a window", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- a drone around your head, for headphones");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  binaural-demo\n"
		"  binaural-demo --out drone.wav\n"
		"  binaural-demo --ears headphones --out drone-before.wav\n"
		"  binaural-demo --head h10 --open --out drone-h10.wav\n"
		"  binaural-demo --frames 900 --screenshot over-the-top.png\n"
		"  binaural-demo --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (g_strcmp0 (opt_ears, "headphones") == 0)
		ears = LRG_AIR_EARS_HEADPHONES;
	else if (opt_ears != NULL && g_strcmp0 (opt_ears, "binaural") != 0)
	{
		g_printerr ("binaural-demo: --ears is binaural or headphones, not %s\n", opt_ears);
		return 1;
	}
	if (opt_self_test)
		return self_test ();
	if (opt_out != NULL)
	{
		guint              frames;
		g_autofree gfloat *out = render_flight (ears, opt_head, !opt_open, &frames);

		if (!write_wav (opt_out, out, frames, &error))
		{
			g_printerr ("binaural-demo: %s\n", error->message);
			return 1;
		}
		g_print ("%s: %.0f s\n", opt_out, (gdouble) frames / RATE);
		return 0;
	}

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (1920, 1080, "libregnum - binaural sound");
	grl_window_set_target_fps (window, 60);
	canvas = LoadRenderTexture (1920, 1080);
	font = GetFontDefault ();
	memset (&meter, 0, sizeof meter);
	heads = lrg_hrtf_list_names ();
	place_init (&place, ears, opt_head, !opt_open, opt_screenshot != NULL);
	if (opt_screenshot == NULL)
	{
		LrgAudioManager *manager = lrg_audio_manager_get_default ();

		lrg_air_sound_set_ear_func (place.sound, hear, tape, NULL);
		mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_audio_manager_set_mixer (manager, mixer);
		(void) lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (place.sound), "master", 1.0f);
	}

	while (!grl_window_should_close (window))
	{
		const gfloat here[3] = { 0.0f, EAR_HEIGHT, 0.0f };
		const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat       ahead[3];
		gfloat       at[3];
		guint        leg;

		if (opt_screenshot == NULL)
		{
			if (IsKeyPressed (KEY_B))
			{
				ears = ears == LRG_AIR_EARS_BINAURAL ? LRG_AIR_EARS_HEADPHONES : LRG_AIR_EARS_BINAURAL;
				lrg_air_sound_set_ears (place.sound, ears);
			}
			if (IsKeyPressed (KEY_H) && heads[0] != NULL)
			{
				which = (which + 1u) % g_strv_length (heads);
				g_free (opt_head);
				opt_head = g_strdup (heads[which]);
				lrg_air_sound_set_head_name (place.sound, opt_head);
			}
			if (IsKeyPressed (KEY_SPACE))
				held = !held;
			if (IsKeyPressed (KEY_R))
				time = 0.0;
			if (IsKeyDown (KEY_LEFT))
				turned -= 0.03f;
			if (IsKeyDown (KEY_RIGHT))
				turned += 0.03f;
		}
		if (!held)
			time += 1.0 / 60.0;
		leg = fly (time, at);
		ahead[0] = sinf (turned);
		ahead[1] = 0.0f;
		ahead[2] = -cosf (turned);
		lrg_air_sound_move (place.sound, place.id, at, NULL);
		lrg_air_sound_set_listener (place.sound, here, ahead, up);
		lrg_air_sound_update (place.sound);
		if (opt_screenshot != NULL)
		{
			gfloat out[2 * FRAME];

			memset (out, 0, sizeof out);
			lrg_air_sound_render_pressure (place.sound, out, FRAME, 2);
			meter_feed (&meter, out, FRAME);
		}
		else
		{
			gfloat last[2 * 1024];
			guint  now;
			guint  i;

			lrg_audio_manager_update (lrg_audio_manager_get_default ());
			now = (guint) g_atomic_int_get (&tape->written);
			for (i = 0; i < 1024; i++)
			{
				last[2u * i] = tape->samples[2u * ((now - 1024u + i) % TAPE)];
				last[2u * i + 1u] = tape->samples[2u * ((now - 1024u + i) % TAPE) + 1u];
			}
			meter_feed (&meter, last, 1024);
		}

		grl_window_begin_drawing (window);
		BeginTextureMode (canvas);
		ClearBackground (GROUND);
		DrawTextEx (font, "A drone around your head", (Vector2) { 60, 40 }, 50, 2, INK);
		DrawTextEx (font, TextFormat ("%s     ears: %s", legs[leg].name, ears == LRG_AIR_EARS_BINAURAL
		                              ? TextFormat ("measured, %s", opt_head != NULL ? opt_head : "ku100") : "a ball, as before"),
		            (Vector2) { 60, 104 }, 30, 1, DRONE);
		draw_view (font, (Rectangle) { 60, 160, 880, 560 }, FALSE, at, turned, time);
		draw_view (font, (Rectangle) { 980, 160, 880, 560 }, TRUE, at, turned, time);
		draw_meter (font, (Rectangle) { 60, 750, 1800, 260 }, &meter);
		DrawTextEx (font, "B other ears    H next head    left, right turn    Space hold    R again    headphones, not speakers",
		            (Vector2) { 60, 1030 }, 24, 1, FAINT);
		EndTextureMode ();
		DrawTexturePro (canvas.texture, (Rectangle) { 0, 0, 1920, -1080 },
		                (Rectangle) { 0, 0, (gfloat) GetScreenWidth (), (gfloat) GetScreenHeight () }, (Vector2) { 0, 0 }, 0.0f, WHITE);
		grl_window_end_drawing (window);
		if (opt_screenshot != NULL && (gint) ++frame >= opt_frames)
		{
			Image image = LoadImageFromTexture (canvas.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("binaural-demo: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
	}
	UnloadRenderTexture (canvas);
	if (mixer != NULL)
		lrg_audio_manager_set_mixer (lrg_audio_manager_get_default (), NULL);
	g_clear_object (&mixer);
	place_clear (&place);
	return 0;
}
