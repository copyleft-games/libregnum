/* lrg-soft-sound.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a cushion, a bed or a leak sounds like, from what it does.
 *
 * - A thud is air that is stopped along with what lands: of the force F that stops it, air has
 *   the share of its density by that of the thing, and p = share x (dF/dt) / (2 pi c r)
 *   (Curle's dipole, known; the force on a hard floor itself makes no sound, its mirror image
 *   takes that away).  What takes long to stop makes only sound that nobody hears, so that a
 *   soft landing is a soft sound without anybody saying so.
 * - Rustling is a small share of the work that rubbing cloth takes, as noise.
 * - Hissing is Lighthill's law of a jet: its power goes as the eighth power of its speed.
 * - Springs tick as they slip where they are tied: a guess altogether.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-pulse.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-soft-holder-private.h"
#include "lrg-soft-private.h"

#define RATE        (48000.0)
#define SOUND_SPEED (343.0)
#define IMPEDANCE   (413.0)
#define RUSTLES     (3e-6)         /* of the work, a guess */
#define STIRS       (0.02)         /* s: J of cloth in motion by this are W that rub in it: a guess */
#define JET         (1e-4)         /* Lighthill's constant for cold jets: known, by its size */
#define TICKS       (0.03)         /* m that all springs move together for a tick: a guess */
#define TICK_LOUD   (0.004)        /* Pa at 1 m: a guess */
#define QUIET       (2e-5)
#define NEW_THERE   (0.15)         /* s */
#define LOWEST      (45.0)         /* Hz: steps of 1/60 s know nothing of what is far above that, and nobody hears what is below */

static gdouble
toss (SoftVoice *self)
{
	self->dice = self->dice * 1664525u + 1013904223u;
	return (self->dice >> 8) / 8388608.0 - 1.0;
}

void
_lrg_soft_voice_step (SoftVoice    *self,
                      LrgSoftBody  *body,
                      LrgWorld3D   *world,
                      const gfloat *place,
                      gdouble       loudness,
                      gdouble       dt)
{
	const guint n = (guint) (dt * RATE + 0.5);
	const gdouble share = 1.2 * MAX (lrg_soft_body_get_volume (body), 0.0) / MAX (lrg_soft_thing_get_mass (LRG_SOFT_THING (body)), 1e-3);
	gdouble     rubbed, moving = 0.0, strained = 0.0, load, leak, pressure, wanted, hiss = 0.0, tone = 2000.0;
	guint       i, s;

	/* what presses it from above presses the floor as well: that is counted twice */
	load = 0.5 * lrg_soft_body_get_load (body, &rubbed);
	/* what a level is furnished with takes its weight on in the first steps: that is no blow */
	self->age += dt;
	leak = lrg_soft_body_get_leak (body);
	pressure = fabs (lrg_soft_body_get_pressure (body));
	if (lrg_soft_thing_is_asleep (LRG_SOFT_THING (body)) && leak <= 0.0)
	{
		self->begun = FALSE;
		self->n = 0;
		self->hush = 0.0;
		return;
	}
	if (!self->begun)
	{
		self->begun = TRUE;
		self->dice = self->dice != 0 ? self->dice : 77u;
		self->loads[0] = self->loads[1] = self->loads[2] = load;
		self->n = 0;
		self->loudest = 0.0;
	}
	if (self->n == 0)
		self->time = lrg_world3d_get_fixed_time (world);
	self->loads[0] = self->loads[1];
	self->loads[1] = self->loads[2];
	self->loads[2] = load;
	lrg_soft_thing_get_energy (LRG_SOFT_THING (body), &moving, &strained);
	wanted = sqrt (RUSTLES * (rubbed + moving / STIRS) * IMPEDANCE / (4.0 * G_PI));
	if (leak > 0.0 && pressure > 1.0)
	{
		const gdouble speed = MIN (sqrt (2.0 * pressure / 1.2), SOUND_SPEED);

		hiss = sqrt (JET * 1.2 * leak * pow (speed, 8.0) / pow (SOUND_SPEED, 5.0) * IMPEDANCE / (4.0 * G_PI));
		tone = CLAMP (0.2 * speed / sqrt (leak), 300.0, 9000.0);
	}
	/* springs, all together: how far they went */
	for (s = lrg_soft_body_get_n_springs (body); s > 0 && moving > 1e-3; s = 0)
		self->creaks += dt * sqrt (2.0 * moving / MAX (lrg_soft_thing_get_mass (LRG_SOFT_THING (body)), 1e-3));
	if (self->creaks > TICKS)
	{
		self->creaks = 0.0;
		self->ring[0] = TICK_LOUD * (1.0 + 0.6 * toss (self));
		self->ring[1] = 0.0;
		self->note = lrg_soft_spring_get_note (lrg_soft_body_get_spring (body, 0)) * (3.0 + floor (2.5 * (1.0 + toss (self))));
	}
	for (i = 0; i < n && self->n < G_N_ELEMENTS (self->samples); i++)
	{
		const gdouble t = (i + 0.5) / n;
		/* the force goes through its values smoothly: a parabola between the middles of steps */
		const gdouble rise = self->age < NEW_THERE ? 0.0 : ((1.0 - t) * (self->loads[1] - self->loads[0]) + t * (self->loads[2] - self->loads[1])) / dt;
		const gdouble noise = toss (self);
		const gdouble a = 1.0 - exp (-2.0 * G_PI * 5000.0 / RATE), b = 1.0 - exp (-2.0 * G_PI * 900.0 / RATE), c = 1.0 - exp (-2.0 * G_PI * tone / RATE);
		gdouble       sound;

		self->hush += (wanted - self->hush) * 0.002;
		self->hiss += (hiss - self->hiss) * 0.002;
		/* noise from 900 Hz to 5 kHz; and about the tone of the jet */
		self->bands[0] += a * (noise - self->bands[0]);
		self->bands[1] += b * (self->bands[0] - self->bands[1]);
		self->bands[2] += c * (noise - self->bands[2]);
		self->bands[3] += 0.3 * c * (self->bands[2] - self->bands[3]);
		sound = MIN (share, 1.0) * rise / (2.0 * G_PI * SOUND_SPEED) + 4.5 * self->hush * (self->bands[0] - self->bands[1]) + 3.0 * self->hiss * (self->bands[2] - self->bands[3]);
		if (self->ring[0] > QUIET)
		{
			self->ring[1] += 2.0 * G_PI * self->note / RATE;
			sound += self->ring[0] * (sin (self->ring[1]) + 0.5 * sin (2.76 * self->ring[1]));
			self->ring[0] *= 1.0 - 1.0 / (0.03 * RATE);
		}
		/* what is slower than one hears: a microphone would not either */
		self->bands[4] += (2.0 * G_PI * LOWEST / RATE) * (sound - self->bands[4]);
		sound -= self->bands[4];
		self->bands[5] += (2.0 * G_PI * LOWEST / RATE) * (sound - self->bands[5]);
		sound = loudness * (sound - self->bands[5]);
		self->loudest = MAX (self->loudest, fabs (sound));
		self->samples[self->n++] = (gfloat) sound;
	}
	if (self->n < G_N_ELEMENTS (self->samples))
		return;
	if (self->loudest > QUIET)
		_lrg_make_emit (world, lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, self->samples, self->n, place, self->time));
	self->n = 0;
	self->loudest = 0.0;
}
