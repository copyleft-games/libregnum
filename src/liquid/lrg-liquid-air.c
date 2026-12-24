/* lrg-liquid-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Joins liquid to the air of its level.  Nothing happens in a level without
 * an LrgAirFlowComponent (wind) or an LrgAirSoundComponent (sound).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-share-private.h"
#include "../air/lrg-air-sound-bus.h"
#include "../air/lrg-air-sound-component.h"
#include "lrg-liquid-air-private.h"
#include "lrg-liquid-component-private.h"
#include "../air/lrg-air-sound-private.h"
#include "lrg-liquid-flow-private.h"
#include "lrg-liquid-sound.h"

#define PLACES      4u          /* that pour at a time, each a sound of its own */
#define APART       1.5f        /* m: falls nearer than that are one place */
#define DEEP        0.3         /* m: from there on it is a floor to the air */
#define STEP        0.125       /* m its surface moves for the air at a time */
#define MOST        3u          /* splashes a step */
#define ONE_PASCAL  93.9794f    /* dB */

typedef struct
{
	LrgLiquidSound *sound;
	guint           id;          /* in the LrgAirSound, 0: not playing */
	gfloat          at[3];
	gfloat          dry;         /* s since something fell */
} Pour;

struct _LiquidAir
{
	LiquidWind     wind;
	LrgLiquidFlow *blown;        /* the flow that has the wind, not a reference */
	LrgBuoyancy   *hears;        /* ref: whose splashes it plays */
	gulong         splash;
	LrgWorld3D    *world;        /* while it hears */
	LrgAirSound   *plays_in;     /* ref */
	Pour           pours[PLACES];
	guint          n_splashes;   /* in this step */
	guint32        count;
	guint          turn;
	gboolean       below;        /* the listener is */
};

LiquidAir *
_lrg_liquid_air_new (void)
{
	LiquidAir *self = g_new0 (LiquidAir, 1);

	_lrg_liquid_wind_init (&self->wind);
	return self;
}

static void
stop_pours (LiquidAir *self)
{
	guint i;

	for (i = 0; i < PLACES; i++)
	{
		if (self->pours[i].id != 0)
			lrg_air_sound_stop (self->plays_in, self->pours[i].id);
		g_clear_object (&self->pours[i].sound);
		self->pours[i].id = 0;
	}
	g_clear_object (&self->plays_in);
}

static void
stop_hearing (LiquidAir *self)
{
	if (self->hears == NULL)
		return;
	if (g_object_get_data (G_OBJECT (self->hears), "lrg-liquid-heard") == self)
		g_object_set_data (G_OBJECT (self->hears), "lrg-liquid-heard", NULL);
	g_clear_signal_handler (&self->splash, self->hears);
	g_clear_object (&self->hears);
}

void
_lrg_liquid_air_leave (LiquidAir  *self,
                       LrgWorld3D *world)
{
	stop_pours (self);
	stop_hearing (self);
	if (world != NULL)
		(void) _lrg_air_share_set_pools (world, NULL, self, NULL, 0);
	g_clear_pointer (&self->wind.state, lrg_air_state_unref);
	if (self->blown != NULL)
		lrg_liquid_flow_set_wind (self->blown, NULL, NULL, NULL);
	self->blown = NULL;
	self->turn = 0;
}

void
_lrg_liquid_air_free (LiquidAir *self)
{
	_lrg_liquid_air_leave (self, NULL);
	_lrg_liquid_wind_clear (&self->wind);
	g_free (self);
}

/* ==========================================================================
 * Wind
 * ========================================================================== */

void
_lrg_liquid_wind_init (LiquidWind *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->wait = 0;
	self->state = NULL;
}

void
_lrg_liquid_wind_clear (LiquidWind *self)
{
	g_clear_pointer (&self->state, lrg_air_state_unref);
	g_weak_ref_clear (&self->air);
}

gboolean
_lrg_liquid_wind_take (LiquidWind *self,
                       LrgWorld3D *world,
                       gfloat     *out_speed)
{
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
	LrgAirFlow          *moves = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;

	*out_speed = 0.0f;
	g_clear_pointer (&self->state, lrg_air_state_unref);
	if (moves == NULL)
		return FALSE;
	g_object_get (lrg_air_flow_get_wind (moves), "speed", out_speed, NULL);
	self->state = lrg_air_flow_ref_state (moves);
	return self->state != NULL;
}

void
_lrg_liquid_wind_at (const gfloat *point,
                     gfloat       *out_velocity,
                     gpointer      user_data)
{
	LiquidWind *self = user_data;

	if (self->state != NULL)
		lrg_air_state_get_velocity (self->state, point, out_velocity);
}

static void
take_wind (LiquidAir     *self,
           LrgWorld3D    *world,
           LrgLiquidFlow *flow)
{
	gfloat speed;

	/* in the calm liquid can come to rest, and then costs nothing */
	if (!_lrg_liquid_wind_take (&self->wind, world, &speed) || speed < 0.5f)
	{
		if (self->blown == flow)
			lrg_liquid_flow_set_wind (flow, NULL, NULL, NULL);
		self->blown = NULL;
		return;
	}
	if (self->blown != flow)
		lrg_liquid_flow_set_wind (flow, _lrg_liquid_wind_at, &self->wind, NULL);
	self->blown = flow;
}

/* ==========================================================================
 * Sound
 * ========================================================================== */

static void
on_splash (LrgBuoyancy     *buoyancy,
           LrgLiquidSplash *splash,
           LiquidAir       *self)
{
	const guint               most = LRG_AIR_PULSE_RATE * 9u / 10u;
	g_autoptr(LrgLiquidSound) sound = NULL;
	g_autoptr(LrgAirPulse)    pulse = NULL;
	g_autofree gfloat        *samples = NULL;
	gfloat                    peak = 0.0f;
	guint                     n = most;
	guint                     i;

	(void) buoyancy;
	if (self->world == NULL || self->n_splashes >= MOST || lrg_air_sound_component_find (self->world) == NULL)
		return;
	self->n_splashes++;
	sound = lrg_liquid_sound_new (NULL, LRG_AIR_PULSE_RATE, 7u + self->count++);
	if (!lrg_liquid_sound_add_splash (sound, splash, 0.0f))
		return;
	samples = g_new0 (gfloat, most);
	lrg_liquid_sound_render (sound, self->below, samples, most);
	/* the ear under water takes all for what came through the surface, which
	 * doubles it */
	for (i = 0; i < most && self->below; i++)
		samples[i] *= 0.5f;
	for (i = 0; i < most; i++)
		peak = MAX (peak, fabsf (samples[i]));
	while (n > 0 && fabsf (samples[n - 1u]) < 1e-3f * peak)
		n--;
	if (n < 64)
		return;
	for (i = 0; i < 64; i++)
		samples[n - 1u - i] *= (gfloat) i / 64.0f;
	pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, n, splash->position, lrg_world3d_get_fixed_time (self->world));
	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (self->world), pulse);
}

static gfloat
apart (const gfloat *a,
       const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* Where liquid falls into liquid: the strongest places are heard. */
static void
hear_falls (LiquidAir     *self,
            LrgWorld3D    *world,
            LrgLiquidFlow *flow,
            gfloat         dt)
{
	LrgAirSoundComponent *listens = lrg_air_sound_component_find (world);
	LrgAirSound          *system = listens != NULL ? lrg_air_sound_component_get_sound (listens) : NULL;
	GArray               *falls;
	gboolean              used[PLACES] = { FALSE };
	guint                 i;
	guint                 k;

	if (system != self->plays_in)
	{
		stop_pours (self);
		if (system != NULL)
			self->plays_in = g_object_ref (system);
	}
	if (system == NULL)
		return;
	falls = lrg_liquid_flow_get_falls (flow);
	/* those that sound go on where they are */
	for (i = 0; i < PLACES; i++)
	{
		Pour *pour = &self->pours[i];

		if (pour->sound == NULL)
			continue;
		if (lrg_liquid_sound_listen_to_flow (pour->sound, flow, pour->at, APART, pour->at) > 1e-7f)
		{
			pour->dry = 0.0f;
			lrg_air_sound_move (system, pour->id, pour->at, NULL);
			lrg_liquid_sound_set_below (pour->sound, self->below);
			lrg_air_sound_set_gain (system, pour->id, self->below ? 0.5f : 1.0f);
		}
		else
			pour->dry += dt;
		used[i] = TRUE;
		if (pour->dry > 1.5f || !lrg_air_sound_is_playing (system, pour->id))
		{
			lrg_air_sound_stop (system, pour->id);
			g_clear_object (&pour->sound);
			pour->id = 0;
			used[i] = FALSE;
		}
	}
	for (i = 0; i < PLACES; i++)
	{
		Pour  *pour = &self->pours[i];
		gfloat most = 1e-7f;
		gint   best = -1;
		guint  j;

		if (used[i])
			continue;
		for (j = 0; j < falls->len; j++)
		{
			const LrgLiquidFall *f = &g_array_index (falls, LrgLiquidFall, j);
			gfloat               middle[3] = { f->position[0], f->position[1] - f->height, f->position[2] };

			for (k = 0; k < PLACES; k++)
				if (self->pours[k].sound != NULL && (apart (middle, self->pours[k].at) < APART || apart (f->position, self->pours[k].at) < APART))
					break;
			if (k == PLACES && f->rate * f->height > most)
			{
				most = f->rate * f->height;
				best = (gint) j;
			}
		}
		if (best < 0)
			break;
		memcpy (pour->at, g_array_index (falls, LrgLiquidFall, best).position, sizeof pour->at);
		pour->sound = lrg_liquid_sound_new (lrg_liquid_flow_get_liquid (flow), LRG_AIR_PULSE_RATE, 101u + self->count++);
		pour->dry = 0.0f;
		(void) lrg_liquid_sound_listen_to_flow (pour->sound, flow, pour->at, APART, pour->at);
		pour->id = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (pour->sound), ONE_PASCAL, pour->at);
		if (pour->id == 0)
		{
			g_clear_object (&pour->sound);
			break;
		}
	}
}

/* Whether the listener's head is under, and what is heard there. */
static void
sink_listener (LiquidAir     *self,
               LrgWorld3D    *world,
               LrgLiquidFlow *flow,
               LrgBuoyancy   *buoyancy)
{
	LrgAirSoundComponent *listens = lrg_air_sound_component_find (world);
	g_autoptr(LrgLiquid)  water = NULL;
	LrgLiquidHearing      hearing;
	LrgLiquidSample       s;
	gfloat                head[3];
	gfloat                share = 0.0f;
	guint                 i;

	self->below = FALSE;
	if (listens == NULL || !_lrg_air_sound_component_get_head (listens, head))
		return;
	s.surface = 0.0f;
	if (buoyancy != NULL ? _lrg_buoyancy_sample (buoyancy, head, &s)
	                     : flow != NULL && lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), head, &s))
		/* within 10 cm, and not on the storey below */
		share = head[1] > s.floor - 0.1f ? CLAMP ((s.surface - head[1] + 0.05f) / 0.1f, 0.0f, 1.0f) : 0.0f;
	if (share <= 0.0f)
	{
		_lrg_air_sound_component_immerse (listens, self, 0.0f, 0.0f, NULL);
		return;
	}
	water = lrg_liquid_new_preset (NULL);
	lrg_liquid_get_hearing (flow != NULL ? lrg_liquid_flow_get_liquid (flow) : water, FALSE, TRUE, &hearing);
	for (i = 0; i < 8; i++)
		hearing.ear_gain[i] *= hearing.surface_gain;
	_lrg_air_sound_component_immerse (listens, self, share, s.surface, hearing.ear_gain);
	self->below = share > 0.5f;
}

void
_lrg_liquid_air_step (LiquidAir     *self,
                      LrgWorld3D    *world,
                      LrgLiquidFlow *flow,
                      LrgBuoyancy   *buoyancy,
                      LrgAirGrid    *own,
                      gfloat         dt)
{
	self->world = world;
	self->n_splashes = 0;
	if (buoyancy != self->hears)
	{
		stop_hearing (self);
		/* several components share one: the first plays its splashes */
		if (buoyancy != NULL && g_object_get_data (G_OBJECT (buoyancy), "lrg-liquid-heard") == NULL)
		{
			self->hears = g_object_ref (buoyancy);
			g_object_set_data (G_OBJECT (buoyancy), "lrg-liquid-heard", self);
			self->splash = g_signal_connect (buoyancy, "splash", G_CALLBACK (on_splash), self);
		}
	}
	sink_listener (self, world, flow, buoyancy);
	if (flow == NULL)
		return;
	take_wind (self, world, flow);
	if (self->turn % 3u == 0)
		hear_falls (self, world, flow, 3.0f * dt);
	if (self->turn % 30u == 0)
	{
		g_autoptr(GArray) pools = g_array_new (FALSE, TRUE, sizeof (AirPool));

		_lrg_liquid_flow_find_pools (flow, DEEP, STEP, pools);
		(void) _lrg_air_share_set_pools (world, own, self, (const AirPool *) (gpointer) pools->data, pools->len);
	}
	self->turn++;
}
