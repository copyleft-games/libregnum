/* lrg-footstep-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three things sound in a step.  The heel is a mass on a spring, the sole, and strikes what
 * is there: that rings.  While the weight comes on and goes off, whatever is loose is
 * pressed together: grains break and slip, each a tiny blow, as many as there is work done on
 * them.  And what is wet lets go of the sole with a smack.  How each ground rings and how loud
 * its grains are is a guess, by ear and by eye on spectra; how steps differ by speed, care,
 * sole and weight follows from the force.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../automotive/lrg-vehicle-sound-private.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-footstep-sound.h"
#include "lrg-stride.h"

#define LEG_MASS   (1.6)     /* kg of the foot and what of the shin stops with it */
#define HEEL       (9e-4)    /* m2 of the heel that comes down first */
#define THICK      (0.02)    /* m of sole under it */
#define COMES_DOWN (0.30)    /* of the speed ahead that a heel has downwards as it lands, by film */
#define TAIL       (0.35f)   /* s after the foot is gone */
#define RINGS      (4u)
#define GRAINS     (6u)      /* that ring at a time */

/* How a ground sounds */
typedef struct
{
	const gchar *name;
	const gchar *nick;
	gfloat       hertz[RINGS];
	gfloat       lasts;          /* s of the lowest; the others by their pitch */
	gfloat       rings;          /* Pa for a blow of 1 N s that is over at once */
	gfloat       gives;          /* s that the ground itself takes to stop a heel */
	gfloat       grains;         /* a second while the weight changes as fast as it does in a walk */
	gfloat       grain;          /* Pa of each */
	gfloat       low;            /* Hz of the grains */
	gfloat       high;
	gfloat       rub;            /* Pa of a sole that slides 1 m/s */
	gfloat       smacks;         /* Pa as it lets go */
} Ground;

static const Ground grounds[] = {
	{ "LRG_FOOTSTEP_GROUND_STONE", "stone", { 92.0f, 210.0f, 640.0f, 1750.0f }, 0.012f, 0.420f, 0.0004f, 24.0f, 0.0016f, 1800.0f, 5200.0f, 0.020f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_TILE", "tile", { 130.0f, 480.0f, 1350.0f, 3100.0f }, 0.020f, 0.400f, 0.0003f, 14.0f, 0.0014f, 2400.0f, 6500.0f, 0.024f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_BOARDS", "boards", { 78.0f, 165.0f, 330.0f, 720.0f }, 0.060f, 0.340f, 0.0020f, 7.0f, 0.0030f, 500.0f, 1500.0f, 0.016f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_METAL", "metal", { 170.0f, 455.0f, 1120.0f, 2640.0f }, 0.180f, 0.240f, 0.0004f, 9.0f, 0.0030f, 1800.0f, 4200.0f, 0.026f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_CARPET", "carpet", { 62.0f, 118.0f, 220.0f, 400.0f }, 0.014f, 0.028f, 0.0090f, 160.0f, 0.00035f, 1200.0f, 4000.0f, 0.006f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_GRASS", "grass", { 58.0f, 105.0f, 190.0f, 350.0f }, 0.012f, 0.022f, 0.0110f, 420.0f, 0.0010f, 2200.0f, 7500.0f, 0.010f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_LEAVES", "leaves", { 60.0f, 110.0f, 200.0f, 380.0f }, 0.012f, 0.020f, 0.0110f, 620.0f, 0.0042f, 1500.0f, 7000.0f, 0.060f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_SOIL", "soil", { 56.0f, 112.0f, 205.0f, 390.0f }, 0.013f, 0.032f, 0.0070f, 210.0f, 0.0008f, 700.0f, 2600.0f, 0.010f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_SAND", "sand", { 52.0f, 98.0f, 180.0f, 330.0f }, 0.010f, 0.020f, 0.0140f, 2600.0f, 0.00055f, 2600.0f, 8500.0f, 0.016f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_GRAVEL", "gravel", { 64.0f, 128.0f, 260.0f, 520.0f }, 0.012f, 0.030f, 0.0060f, 520.0f, 0.0068f, 900.0f, 4600.0f, 0.070f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_MUD", "mud", { 50.0f, 92.0f, 170.0f, 300.0f }, 0.016f, 0.026f, 0.0160f, 90.0f, 0.0010f, 350.0f, 1100.0f, 0.008f, 0.0600f },
	{ "LRG_FOOTSTEP_GROUND_SNOW", "snow", { 54.0f, 96.0f, 175.0f, 310.0f }, 0.010f, 0.014f, 0.0180f, 900.0f, 0.0036f, 420.0f, 2300.0f, 0.020f, 0.0f },
	{ "LRG_FOOTSTEP_GROUND_ICE", "ice", { 105.0f, 290.0f, 880.0f, 2300.0f }, 0.030f, 0.340f, 0.0004f, 10.0f, 0.0018f, 2500.0f, 7000.0f, 0.010f, 0.0f }
};

GType
lrg_footstep_ground_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static GEnumValue values[G_N_ELEMENTS (grounds) + 1];
		GType             made;
		guint             i;

		for (i = 0; i < G_N_ELEMENTS (grounds); i++)
		{
			values[i].value = (gint) i;
			values[i].value_name = grounds[i].name;
			values[i].value_nick = grounds[i].nick;
		}
		made = g_enum_register_static ("LrgFootstepGround", values);
		g_once_init_leave (&type, made);
	}
	return type;
}

void
lrg_footstep_init (LrgFootstep       *step,
                   LrgFootstepGround  ground)
{
	g_return_if_fail (step != NULL);

	memset (step, 0, sizeof *step);
	step->ground = ground;
	step->weight = 785.0;
	step->speed = 1.3;
	step->duty = 0.62;
	step->seconds = 0.61;
	step->hardness = 55.0;
	step->shoe = 0.35;
	step->span = 0.5;
	step->seed = 1;
}

static gdouble
usual (gdouble value,
       gdouble low,
       gdouble high,
       gdouble otherwise)
{
	return isfinite (value) ? CLAMP (value, low, high) : otherwise;
}

static LrgFootstep
tidy (const LrgFootstep *step)
{
	LrgFootstep is = *step;

	is.ground = (LrgFootstepGround) CLAMP ((gint) step->ground, 0, (gint) G_N_ELEMENTS (grounds) - 1);
	is.weight = usual (step->weight, 1.0, 1e4, 785.0);
	is.speed = usual (fabs (step->speed), 0.0, 12.0, 1.3);
	is.care = usual (step->care, 0.0, 1.0, 0.0);
	is.duty = usual (step->duty, 0.15, 0.95, 0.62);
	is.seconds = usual (step->seconds, 0.05, 3.0, 0.61);
	is.hardness = usual (step->hardness, 5.0, 98.0, 55.0);
	is.shoe = usual (step->shoe, 0.0, 10.0, 0.35);
	is.water = usual (step->water, 0.0, 1.0, 0.0);
	is.sunk = usual (step->sunk, 0.0, 1.0, 0.0);
	is.slid = usual (step->slid, 0.0, 1.0, 0.0);
	is.span = usual (step->span, 0.05, 6.0, 0.5);
	return is;
}

gdouble
lrg_footstep_get_blow (const LrgFootstep *step,
                       gdouble           *out_seconds)
{
	LrgFootstep is;
	gdouble     mass, down, stiffness;

	g_return_val_if_fail (step != NULL, 0.0);

	is = tidy (step);
	/* a heavier body walks with a heavier leg */
	mass = LEG_MASS * is.weight / 785.0 + is.shoe;
	down = (0.08 + COMES_DOWN * is.speed) * (1.0 - 0.9 * is.care);
	if (out_seconds != NULL)
	{
		/* Gent (1958): Young's modulus of rubber by its Shore A, in Pa */
		const gdouble young = 9.81e4 * (56.0 + 7.62336 * is.hardness) / (0.137505 * (254.0 - 2.54 * is.hardness));
		const gdouble gives = (gdouble) grounds[is.ground].gives;

		stiffness = young * HEEL / THICK;
		*out_seconds = sqrt (0.25 * G_PI * G_PI * mass / stiffness + gives * gives);
	}
	return mass * down;
}

/* A blow of @blow N s at @at, over in @seconds or so: it rises fast and fades, t exp (-t), so
 * that a long one leaves the high rings quiet and none of them silent. */
static void
strike (gfloat       *out,
        guint         n,
        guint         at,
        gfloat        rate,
        const Ground *ground,
        gfloat        pitch,
        gfloat        blow,
        gfloat        seconds,
        guint32      *random)
{
	SoundRing     rings[RINGS];
	const gfloat  fades = MAX (seconds * rate / 3.0f, 0.3f);
	const guint   width = (guint) (8.0f * fades) + 1u;
	const guint   end = MIN (at + width + (guint) (12.0f * ground->lasts * rate), n);
	guint         i, k;

	memset (rings, 0, sizeof rings);
	for (k = 0; k < RINGS; k++)
		sound_ring_tune (&rings[k], ground->hertz[k] * pitch * (1.0f + 0.04f * sound_random (random)),
		                 ground->lasts * powf (ground->hertz[0] / ground->hertz[k], 0.6f), rate);
	for (i = at; i < end; i++)
	{
		const gfloat t = ((gfloat) (i - at) + 0.5f) / fades;
		const gfloat force = i - at < width ? t * expf (-t) / fades : 0.0f;
		gfloat       sum = 0.0f;

		for (k = 0; k < RINGS; k++)
			sum += sound_ring_step (&rings[k], force) * (1.0f - 0.15f * (gfloat) k);
		out[i] += blow * ground->rings * sum;
	}
}

/* What is loose under the sole, for as long as the foot is down. */
static void
crunch (gfloat            *out,
        guint              n,
        guint              down,
        gfloat             rate,
        const Ground      *ground,
        const LrgFootstep *is,
        guint32           *random)
{
	SoundRing    rings[GRAINS];
	/* the change of the force that a usual walk has in the middle of its rise, by the weight:
	 * so many times in the whole time that the foot is down */
	const gfloat usually = 4.0f;
	const gfloat pressed = (gfloat) (is->weight / 785.0) * (1.0f - 0.55f * (gfloat) is->care);
	const gfloat wet = (gfloat) MIN (is->water / 0.003, 1.0);
	guint        next = 0;
	guint        i, k;
	gfloat       was = 0.0f;

	memset (rings, 0, sizeof rings);
	for (i = 0; i < n && i < down + (guint) (0.05f * rate); i++)
	{
		const gfloat part = (gfloat) i / (gfloat) down;
		gfloat       force = was, change, sum = 0.0f;

		if (i % 32u == 0)
			force = (gfloat) lrg_stride_get_force (is->duty, (gdouble) part, is->care);
		if (i % 32u == 0)
		{
			change = fabsf (force - was) * (gfloat) down / 32.0f / usually;
			was = force;
			/* what is held in this part of a millisecond: more under a foot that comes than
			 * under one that stands or goes */
			change *= part < 0.5f ? 1.0f : 0.6f;
			/* so many more grains, each a little louder */
			{
				const gfloat many = ground->grains * change * pressed * 32.0f / rate * (gfloat) (0.61 / is->seconds);
				guint        count = (guint) many + (0.5f * (sound_random (random) + 1.0f) < many - floorf (many) ? 1u : 0u);

				for (; count > 0; count--)
				{
					SoundRing   *ring = &rings[next];
					const gfloat size = 0.5f * (sound_random (random) + 1.0f);
					const gfloat hertz = ground->low * powf (ground->high / ground->low, 1.0f - size) * (1.0f - 0.45f * wet);

					next = (next + 1u) % GRAINS;
					sound_ring_tune (ring, hertz, 1.6f / hertz + 0.0006f, rate);
					/* few are large, and it goes on from where the ring is */
					ring->y1 += ground->grain * (0.25f + 2.2f * size * size * size) * (sound_random (random) < 0.0f ? -1.0f : 1.0f) * sqrtf (pressed);
				}
			}
		}
		for (k = 0; k < GRAINS; k++)
			sum += sound_ring_step (&rings[k], 0.0f);
		out[i] += sum;
	}
}

/* A sole that slides: rough noise as fast as it goes. */
static void
rub (gfloat            *out,
     guint              n,
     guint              down,
     gfloat             rate,
     const Ground      *ground,
     const LrgFootstep *is,
     guint32           *random)
{
	/* some mm of it are in every step, as the toes leave */
	const gfloat far = 0.006f * (1.0f - 0.8f * (gfloat) is->care) + (gfloat) is->slid;
	const guint  from = is->slid > 0.03 ? down / 20u : (guint) (0.82f * (gfloat) down);
	const guint  long_ = MAX ((guint) ((is->slid > 0.03 ? 0.25f : 0.13f) * rate), 16u);
	const gfloat fast = far * rate / (gfloat) long_;
	const gfloat dull = 1.0f - expf (-SOUND_TAU * MIN (ground->high, 0.4f * rate) / rate);
	const gfloat thin = 1.0f - expf (-SOUND_TAU * 500.0f / rate);
	gfloat       low = 0.0f, base = 0.0f;
	guint        i;

	for (i = 0; i < long_ && from + i < n; i++)
	{
		const gfloat shape = sinf ((gfloat) G_PI * ((gfloat) i + 0.5f) / (gfloat) long_);

		low += (sound_random (random) - low) * dull;
		base += (low - base) * thin;
		out[from + i] += 1.6f * ground->rub * fast * shape * shape * (low - base);
	}
}

/* Water that is thrown aside and falls back. */
static void
splash (gfloat            *out,
        guint              n,
        gfloat             rate,
        const LrgFootstep *is,
        gfloat             blow,
        guint32           *random)
{
	const gfloat deep = (gfloat) MIN (is->water / 0.02, 1.0);
	const gfloat loud = 0.030f * sqrtf (deep) * MIN (blow / 0.9f, 3.0f);
	SoundRing    drops[GRAINS];
	gfloat       low = 0.0f, base = 0.0f;
	const gfloat dull = 1.0f - expf (-SOUND_TAU * 5200.0f / rate), thin = 1.0f - expf (-SOUND_TAU * 420.0f / rate);
	guint        next = 0, i, k;

	if (!(is->water > 2e-4))
		return;
	memset (drops, 0, sizeof drops);
	for (i = 0; i < n && i < (guint) (0.55f * rate); i++)
	{
		const gfloat t = (gfloat) i / rate;
		gfloat       sum;

		low += (sound_random (random) - low) * dull;
		base += (low - base) * thin;
		sum = loud * (low - base) * 2.2f * sound_ease (t / 0.008f) * expf (-t / 0.055f);
		/* bubbles that drops leave: they rise in pitch as they close */
		if (0.5f * (sound_random (random) + 1.0f) < 130.0f * deep * expf (-t / 0.16f) / rate)
		{
			sound_ring_tune (&drops[next], 700.0f + 1900.0f * (sound_random (random) + 1.0f), 0.007f, rate);
			drops[next].y1 += 0.35f * loud;
			next = (next + 1u) % GRAINS;
		}
		for (k = 0; k < GRAINS; k++)
			sum += sound_ring_step (&drops[k], 0.0f);
		out[i] += sum;
	}
}

/* Mud lets go: air runs in under the sole, faster and faster, and it smacks. */
static void
let_go (gfloat            *out,
        guint              n,
        guint              down,
        gfloat             rate,
        const Ground      *ground,
        const LrgFootstep *is,
        guint32           *random)
{
	const gfloat loud = ground->smacks * (gfloat) MIN (0.35 + is->sunk / 0.05, 1.6) * (1.0f - 0.6f * (gfloat) is->care);
	const guint  from = (guint) (0.86f * (gfloat) down);
	const guint  long_ = (guint) (0.17f * rate);
	gfloat       phase = 0.0f, first = 0.0f, second = 0.0f, low = 0.0f;
	guint        i;

	if (!(ground->smacks > 0.0f))
		return;
	for (i = 0; i < long_ && from + i < n; i++)
	{
		const gfloat u = (gfloat) i / (gfloat) long_;
		const gfloat hertz = 170.0f + 520.0f * u * u;

		const gfloat dull = 1.0f - expf (-SOUND_TAU * 2.0f * hertz / rate);

		/* three times: wet things do not hiss */
		phase += hertz / rate;
		first += (sound_random (random) - first) * dull;
		second += (first - second) * dull;
		low += (3.0f * second - low) * dull;
		/* it gurgles more the nearer it is */
		out[from + i] += loud * (u * u * (1.1f * sinf (SOUND_TAU * phase) * (0.6f + 0.8f * low) + 1.2f * low)) * (u > 0.93f ? (1.0f - u) / 0.07f : 1.0f);
	}
}

gdouble
lrg_footstep_get_loudness (const LrgFootstep *step)
{
	/* fitted to the levels of the sounds themselves: a hard floor by the blow of the heel, a loose
	 * one by its grains, which care makes quieter */
	static const struct
	{
		gfloat hard, loose, care;
	} all[] = {
		{ 42.8f, 0.0f, 0.0f }, { 44.8f, 0.0f, 0.0f }, { 47.8f, 0.0f, 0.0f }, { 47.8f, 0.0f, 0.0f }, { 0.0f, 31.0f, 9.0f },
		{ 0.0f, 38.0f, 7.0f }, { 0.0f, 55.0f, 6.0f }, { 0.0f, 44.0f, 9.0f }, { 0.0f, 38.0f, 8.0f }, { 0.0f, 64.0f, 7.0f },
		{ 0.0f, 48.0f, 10.0f }, { 0.0f, 64.0f, 4.0f }, { 44.8f, 0.0f, 0.0f }
	};
	LrgFootstep is;
	gdouble     blow, level;

	g_return_val_if_fail (step != NULL, 0.0);
	is = tidy (step);
	blow = 8.685889638065035 * lrg_det_log (MAX (lrg_footstep_get_blow (&is, NULL), 1e-4));
	if (all[is.ground].hard > 0.0f)
		level = (gdouble) all[is.ground].hard + blow + 0.36 * MAX (is.hardness - 60.0, 0.0);
	else
		level = (gdouble) all[is.ground].loose - (gdouble) all[is.ground].care * lrg_det_pow (is.care, 1.5) + 9.0 * lrg_det_log (MAX (is.weight / 785.0, 0.05));
	/* a splash is a splash on any ground */
	if (is.water > 0.003)
		level = MAX (level, 60.0 - 6.0 * is.care);
	return MAX (level, 0.0);
}

gfloat *
lrg_footstep_synthesize (const LrgFootstep *step,
                         guint              rate,
                         guint             *out_length)
{
	LrgFootstep   is;
	const Ground *ground;
	gfloat       *out;
	gfloat        pitch = 1.0f;
	gfloat        blow;
	gdouble       seconds;
	guint32       random;
	guint         down;
	guint         n;
	guint         i;

	g_return_val_if_fail (step != NULL, NULL);
	g_return_val_if_fail (out_length != NULL, NULL);

	rate = CLAMP (rate, 8000u, 96000u);
	is = tidy (step);
	ground = &grounds[is.ground];
	random = (is.seed * 2654435761u) | 1u;
	for (i = 0; i < 4u; i++)
		(void) sound_random (&random);
	down = (guint) (is.seconds * rate);
	n = down + (guint) (TAIL * (gfloat) rate);
	out = g_new0 (gfloat, n);
	blow = (gfloat) lrg_footstep_get_blow (&is, &seconds);
	/* a longer board has a lower voice */
	if (is.ground == LRG_FOOTSTEP_GROUND_BOARDS || is.ground == LRG_FOOTSTEP_GROUND_METAL)
		pitch = powf (0.5f / (gfloat) is.span, 0.7f);
	/* the heel, and the ball that slaps down after it, softer; a runner lands on all of it */
	strike (out, n, 0, (gfloat) rate, ground, pitch, blow, (gfloat) seconds, &random);
	if (is.duty > 0.5)
		strike (out, n, (guint) (0.13f * (gfloat) down), (gfloat) rate, ground, 1.12f * pitch, 0.45f * blow, 1.6f * (gfloat) seconds, &random);
	/* A heel of leather or wood gives so little that its edge clicks before the rest of it is
	 * down: a small part of the blow, over in a third of a millisecond. */
	if (is.hardness > 70.0)
	{
		const gfloat hard = sound_ease (((gfloat) is.hardness - 70.0f) / 25.0f);

		strike (out, n, 0, (gfloat) rate, ground, pitch, 0.22f * hard * blow, 3.3e-4f + ground->gives, &random);
	}
	crunch (out, n, down, (gfloat) rate, ground, &is, &random);
	rub (out, n, down, (gfloat) rate, ground, &is, &random);
	splash (out, n, (gfloat) rate, &is, blow, &random);
	let_go (out, n, down, (gfloat) rate, ground, &is, &random);
	/* it ends in silence */
	for (i = 0; i < MIN (n, rate / 50u); i++)
		out[n - 1u - i] *= (gfloat) i / (gfloat) (rate / 50u);
	*out_length = n;
	return out;
}

gdouble
lrg_footstep_get_level (const gfloat *samples,
                        guint         n,
                        guint         rate)
{
	/* the A curve as two steps up from below and one down above (IEC 61672): poles at 20.6
	 * twice, 107.7, 737.9 and 12194 Hz twice */
	const gdouble hertz[6] = { 20.598997, 20.598997, 107.65265, 737.86223, 12194.217, 12194.217 };
	gdouble       state[6] = { 0.0 };
	gdouble       steps[6];
	gdouble       most = 0.0, sum = 0.0;
	guint         window;
	guint         i, k;
	g_autofree gdouble *squares = NULL;

	g_return_val_if_fail (samples != NULL || n == 0, 0.0);
	if (n == 0 || rate < 1000u)
		return 0.0;
	for (k = 0; k < 6u; k++)
		steps[k] = 1.0 - exp (-2.0 * G_PI * MIN (hertz[k], 0.45 * rate) / rate);
	window = MAX (rate / 8u, 1u);
	squares = g_new0 (gdouble, window);
	for (i = 0; i < n; i++)
	{
		gdouble x = isfinite (samples[i]) ? (gdouble) samples[i] : 0.0;

		for (k = 0; k < 6u; k++)
		{
			state[k] += (x - state[k]) * steps[k];
			x = k < 4u ? x - state[k] : state[k];
		}
		/* 2 dB so that 1 kHz stays as it is */
		x *= 1.2589;
		sum += x * x - squares[i % window];
		squares[i % window] = x * x;
		most = MAX (most, sum);
	}
	return most > 0.0 ? 10.0 * log10 (most / window / 4e-10) : 0.0;
}
