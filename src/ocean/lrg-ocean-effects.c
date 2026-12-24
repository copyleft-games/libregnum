/* lrg-ocean-effects.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Spray and bubbles, and voices.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-ocean-effects-private.h"
#include "../air/lrg-air-pulse.h"
#include "../air/lrg-air-sound-component.h"
#include "../graphics/lrg-hash-noise-private.h"

#define MOST       (3000)
#define ONE_PASCAL (93.9794f)     /* dB */

typedef struct
{
	gfloat   at[3];
	gfloat   way[3];
	gfloat   size;        /* m across */
	gfloat   age;
	gboolean bubble;
} Drop;

struct _OceanSpray
{
	Drop      drops[MOST];
	guint     n;
	guint     next;       /* to be written over when there is no room */
	guint32   random;
	Texture2D dot;
};

OceanSpray *
_lrg_ocean_spray_new (void)
{
	OceanSpray *self = g_new0 (OceanSpray, 1);

	self->random = 0x5eaf0a3u;
	return self;
}

void
_lrg_ocean_spray_free (OceanSpray *self)
{
	if (self->dot.id != 0 && IsWindowReady ())
		UnloadTexture (self->dot);
	g_free (self);
}

static gfloat
unit (OceanSpray *self)
{
	return 2.0f * (gfloat) lrg_hash_next_unit (&self->random) - 1.0f;
}

void
_lrg_ocean_spray_add (OceanSpray   *self,
                      gboolean      bubbles,
                      const gfloat *point,
                      gfloat        radius,
                      const gfloat *velocity,
                      gfloat        spread,
                      guint         n)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (!isfinite (point[k]) || !isfinite (velocity[k]))
			return;
	n = MIN (n, 400u);
	while (n-- > 0)
	{
		Drop  *d;
		gfloat u;

		if (self->n < MOST)
			d = &self->drops[self->n++];
		else
			d = &self->drops[self->next++ % MOST];
		for (k = 0; k < 3; k++)
		{
			d->at[k] = point[k] + radius * unit (self) * (k == 1 ? 0.3f : 1.0f);
			d->way[k] = velocity[k] + spread * unit (self);
		}
		/* few are large */
		u = fabsf (unit (self));
		d->size = bubbles ? 0.006f + 0.014f * u * u : 0.004f + 0.022f * u * u * u;
		d->age = 0.0f;
		d->bubble = bubbles;
	}
}

void
_lrg_ocean_spray_advance (OceanSpray   *self,
                          LrgOcean     *ocean,
                          const gfloat *wind,
                          gfloat        dt)
{
	guint i;

	if (!(dt > 0.0f))
		return;
	dt = MIN (dt, 0.1f);
	for (i = 0; i < self->n;)
	{
		Drop        *d = &self->drops[i];
		const gfloat surface = lrg_ocean_get_height (ocean, d->at[0], d->at[2]);
		gboolean     gone;
		guint        k;

		if (d->bubble)
		{
			/* bubbles of a centimetre rise at a quarter of a metre a second,
			 * whatever their size (Clift and others 1978), and wobble */
			const gfloat keep = expf (-dt / 0.12f);

			d->way[0] = d->way[0] * keep + 0.05f * unit (self);
			d->way[1] = d->way[1] * keep + 0.25f * (1.0f - keep);
			d->way[2] = d->way[2] * keep + 0.05f * unit (self);
			gone = d->at[1] > surface - 0.01f || d->age > 40.0f;
		}
		else
		{
			/* what a drop of that size falls with at last: 9 m/s for 5 mm */
			const gfloat last = 9.0f * sqrtf (MIN (d->size / 0.005f, 1.5f));
			gfloat       rel[3];
			gfloat       speed;

			for (k = 0; k < 3; k++)
				rel[k] = d->way[k] - wind[k];
			speed = sqrtf (rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
			for (k = 0; k < 3; k++)
				d->way[k] -= rel[k] * (1.0f - 1.0f / (1.0f + dt * 9.81f * speed / (last * last)));
			d->way[1] -= 9.81f * dt;
			gone = (d->at[1] < surface && d->way[1] < 0.0f && d->age > 0.05f) || d->age > 10.0f;
		}
		for (k = 0; k < 3; k++)
			d->at[k] += dt * d->way[k];
		d->age += dt;
		if (gone)
		{
			if (i % 4 == 0)
				lrg_ocean_add_foam (ocean, d->at[0], d->at[2], 0.4f, 0.25f);
			*d = self->drops[--self->n];
			continue;
		}
		i++;
	}
}

guint
_lrg_ocean_spray_count (OceanSpray *self)
{
	return self->n;
}

void
_lrg_ocean_spray_draw (OceanSpray   *self,
                       const gfloat *eye)
{
	guint i;

	if (self->n == 0 || !IsWindowReady ())
		return;
	if (self->dot.id == 0)
	{
		guint8 pixels[32 * 32 * 4];
		Image  image;
		guint  x, y;

		/* a ball that is bright at its rim, as clear ones are */
		for (y = 0; y < 32; y++)
			for (x = 0; x < 32; x++)
			{
				const gfloat r = hypotf ((gfloat) x - 15.5f, (gfloat) y - 15.5f) / 15.0f;
				const gfloat a = r < 1.0f ? (0.35f + 0.65f * r * r * r) * CLAMP ((1.0f - r) * 6.0f, 0.0f, 1.0f) : 0.0f;
				guint8      *p = &pixels[(y * 32 + x) * 4];

				p[0] = p[1] = p[2] = 255;
				p[3] = (guint8) (255.0f * a);
			}
		image.data = pixels;
		image.width = image.height = 32;
		image.mipmaps = 1;
		image.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
		self->dot = LoadTextureFromImage (image);
		if (self->dot.id == 0)
			return;
		SetTextureFilter (self->dot, TEXTURE_FILTER_BILINEAR);
	}
	rlDrawRenderBatchActive ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	rlSetTexture (self->dot.id);
	rlBegin (RL_QUADS);
	for (i = 0; i < self->n; i++)
	{
		const Drop *d = &self->drops[i];
		const gfloat to[3] = { eye[0] - d->at[0], eye[1] - d->at[1], eye[2] - d->at[2] };
		const gfloat far = sqrtf (to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
		const gfloat flat = MAX (hypotf (to[0], to[2]), 1e-4f);
		/* never smaller than a pixel or so, but fainter then */
		const gfloat size = MAX (d->size, 0.0016f * far);
		const gfloat faint = CLAMP (d->size / size, 0.15f, 1.0f);
		/* sideways, and up as the eye sees it */
		const gfloat rx = 0.5f * size * to[2] / flat, rz = -0.5f * size * to[0] / flat;
		const gfloat ux = -0.5f * size * to[0] * to[1] / (flat * MAX (far, 1e-4f));
		const gfloat uy = 0.5f * size * flat / MAX (far, 1e-4f);
		const gfloat uz = -0.5f * size * to[2] * to[1] / (flat * MAX (far, 1e-4f));

		if (far > 80.0f || far < 0.05f)
			continue;
		rlColor4ub (d->bubble ? 190 : 235, d->bubble ? 225 : 242, 245, (guint8) (faint * (d->bubble ? 170.0f : 200.0f)));
		rlTexCoord2f (0.0f, 1.0f);
		rlVertex3f (d->at[0] - rx - ux, d->at[1] - uy, d->at[2] - rz - uz);
		rlTexCoord2f (1.0f, 1.0f);
		rlVertex3f (d->at[0] + rx - ux, d->at[1] - uy, d->at[2] + rz - uz);
		rlTexCoord2f (1.0f, 0.0f);
		rlVertex3f (d->at[0] + rx + ux, d->at[1] + uy, d->at[2] + rz + uz);
		rlTexCoord2f (0.0f, 0.0f);
		rlVertex3f (d->at[0] - rx + ux, d->at[1] + uy, d->at[2] - rz + uz);
	}
	rlEnd ();
	rlSetTexture (0);
	rlDrawRenderBatchActive ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
}

/* ==========================================================================
 * Voices
 * ========================================================================== */

void
_lrg_ocean_voice_stop (OceanVoice *self)
{
	if (self->id != 0 && self->plays_in != NULL)
		lrg_air_sound_stop (self->plays_in, self->id);
	self->id = 0;
	g_clear_object (&self->plays_in);
	g_clear_object (&self->sound);
}

gboolean
_lrg_ocean_voice_play (OceanVoice   *self,
                       LrgWorld3D   *world,
                       const gfloat *place,
                       gfloat        gain,
                       guint32       seed)
{
	LrgAirSoundComponent *listens = world != NULL ? lrg_air_sound_component_find (world) : NULL;
	LrgAirSound          *system = listens != NULL ? lrg_air_sound_component_get_sound (listens) : NULL;

	if (system == NULL || !isfinite (place[0]) || !isfinite (place[1]) || !isfinite (place[2]))
	{
		_lrg_ocean_voice_stop (self);
		return FALSE;
	}
	if (self->plays_in != system)
		_lrg_ocean_voice_stop (self);
	if (self->sound == NULL)
	{
		self->sound = lrg_ocean_sound_new (LRG_AIR_PULSE_RATE, seed);
		self->plays_in = g_object_ref (system);
	}
	if (self->id != 0 && lrg_air_sound_is_playing (system, self->id))
	{
		lrg_air_sound_move (system, self->id, place, NULL);
		return TRUE;
	}
	self->id = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (self->sound), ONE_PASCAL + gain, place);
	return self->id != 0;
}
