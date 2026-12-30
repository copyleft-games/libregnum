/* lrg-vehicle-sound-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * After each step it reads the vehicle, hands the numbers to its sounds and moves them.
 * The sounds render on the audio thread and take the numbers from atomics, and the
 * air-sound3d of the level sees to walls, distance, Doppler, ears and films.  A sound
 * that has had nothing to say for a while is taken out and made anew when it has.
 *
 * Places come from the entity and not from the wheels: the entity stands between two
 * steps of the physics as the picture does, and a place that jumps from step to step
 * would be heard as a warble by its Doppler.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-crumple-private.h"
#include "lrg-crumple-sound.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-tire-air-sound.h"
#include "lrg-tire-air.h"
#include "lrg-vehicle-systems.h"
#include "../air/lrg-air-sound-component.h"
#include "../audio/lrg-audio-source.h"
#include "../core/lrg-math3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-car-sound.h"
#include "lrg-muffled-sound.h"
#include "lrg-tire-sound.h"
#include "lrg-traction-sound.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-component.h"

#define ONE_PASCAL 93.9794f     /* dB */
#define LINGER     1.0f         /* s that a sound without anything to say stays */
#define TRUCK      7500.0       /* kg */
#define NEW_TREAD  0.008        /* m, a road tire: 0.3 for LrgTireSound */

/* what may be heard at one place */
typedef struct
{
	GObject         *sound;     /* NULL while it is not playing */
	LrgMuffledSound *wall;      /* what is between it and who sits in the vehicle; NULL: nothing ever is */
	guint            voice;
	gfloat           silent;    /* s */
} Voice;

enum
{
	VOICE_AIR,                  /* that a tire loses */
	VOICE_ENGINE,
	VOICE_MOTOR,
	VOICE_WIND,
	VOICE_HORN,
	VOICE_RELAY,
	VOICE_CRASH,
	VOICE_TIRES,
	N_VOICES = VOICE_TIRES + LRG_VEHICLE_SOUND_TIRES
};

struct _LrgVehicleSoundComponent
{
	LrgComponent               parent_instance;

	gfloat                     engine_volume;
	gfloat                     motor_volume;
	gfloat                     tire_volume;
	gfloat                     wind_volume;
	gfloat                     horn_volume;
	gfloat                     horn_pitch;
	gfloat                     relay_volume;
	gfloat                     crash_volume;
	gfloat                     cabin_silence;
	LrgCombustionLayout        layout;
	gfloat                     bank_angle;
	gfloat                     exhaust_length;
	gfloat                     silencer;
	guint                      tires;
	guint                      seed;

	LrgAirSound               *system;      /* that its voices are in */
	Voice                      voices[N_VOICES];
	LrgWorld3D                *home;        /* while in it */
	gulong                     late;
	gboolean                   asked;       /* since the last picture */
	gboolean                   inside;      /* who listens */

	guint                      bangs;       /* of its tires, that were heard */
	gboolean                   counted;     /* so there is a number to go by */
	gdouble                    bent;        /* J that went into its frame, that were heard */
	guint                      panes;       /* bits of those that are gone */
	gboolean                   weighed;     /* so there are numbers to go by */
	gboolean                   there;       /* a vehicle */
	gfloat                     horn;        /* how well it works */
	gboolean                   blinks;      /* the lamps of an indicator are lit */
	gboolean                   clicks;      /* since just now they are, or are not */
	LrgVehicleSoundReading     now;
	LrgVehicleSoundTireReading tire[LRG_VEHICLE_SOUND_TIRES];
};

G_DEFINE_FINAL_TYPE (LrgVehicleSoundComponent, lrg_vehicle_sound_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_ENGINE_VOLUME,
	PROP_MOTOR_VOLUME,
	PROP_TIRE_VOLUME,
	PROP_WIND_VOLUME,
	PROP_HORN_VOLUME,
	PROP_HORN_PITCH,
	PROP_RELAY_VOLUME,
	PROP_CRASH_VOLUME,
	PROP_CABIN_SILENCE,
	PROP_LAYOUT,
	PROP_BANK_ANGLE,
	PROP_EXHAUST_LENGTH,
	PROP_SILENCER,
	PROP_TIRES,
	PROP_SEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Voices
 * ========================================================================== */

static void
hush (LrgVehicleSoundComponent *self,
      Voice                    *voice)
{
	if (voice->voice != 0 && self->system != NULL)
		lrg_air_sound_stop (self->system, voice->voice);
	voice->voice = 0;
	voice->silent = 0.0f;
	g_clear_object (&voice->wall);
	g_clear_object (&voice->sound);
}

static void
hush_all (LrgVehicleSoundComponent *self)
{
	guint i;

	for (i = 0; i < N_VOICES; i++)
		hush (self, &self->voices[i]);
	g_clear_object (&self->system);
	self->now.n_playing = 0;
}

/* Whether the sound of a voice is wanted, now or since a moment ago. */
static gboolean
is_wanted (LrgVehicleSoundComponent *self,
           Voice                    *voice,
           gboolean                  says,
           gfloat                    volume,
           gfloat                    delta)
{
	voice->silent = says ? 0.0f : voice->silent + delta;
	if (volume > 0.0f && self->system != NULL && (says || (voice->sound != NULL && voice->silent < LINGER)))
		return TRUE;
	hush (self, voice);
	return FALSE;
}

/* Puts the sound where it belongs, and begins it.  When the level has no room for more
 * sounds it tries again with the next picture. */
static void
place (LrgVehicleSoundComponent *self,
       Voice                    *voice,
       const gfloat             *at,
       gfloat                    volume)
{
	/* the relay is in there too */
	if (voice->wall == NULL && self->cabin_silence > 0.0f && voice != &self->voices[VOICE_RELAY])
	{
		voice->wall = _lrg_muffled_sound_new (LRG_AUDIO_SOURCE (voice->sound));
		if (voice->voice != 0)
			lrg_air_sound_stop (self->system, voice->voice);
		voice->voice = 0;
	}
	if (voice->wall != NULL)
		_lrg_muffled_sound_set_loss (voice->wall, self->inside ? self->cabin_silence : 0.0f);
	if (voice->voice != 0 && lrg_air_sound_is_playing (self->system, voice->voice))
		lrg_air_sound_move (self->system, voice->voice, at, NULL);
	else
		voice->voice = lrg_air_sound_play_source (self->system, voice->wall != NULL ? LRG_AUDIO_SOURCE (voice->wall) : LRG_AUDIO_SOURCE (voice->sound), ONE_PASCAL, at);
	if (voice->voice == 0)
		return;
	lrg_air_sound_set_gain (self->system, voice->voice, volume);
	self->now.n_playing++;
}

/* Whether who listens is where people sit: between the axles, or a little before the first
 * as in a truck, not wider than the wheels stand and not higher than a cab. */
static gboolean
is_inside (LrgWorld3D                *world,
           const LrgMotorVehicleSpec *spec,
           const gfloat              *matrix)
{
	LrgEntity3D *listener = world != NULL ? lrg_world3d_get_audio_listener (world) : NULL;
	gfloat       at[3];
	gdouble      way[3];
	gdouble      rear = G_MAXDOUBLE, front = -G_MAXDOUBLE, wide = 0.0, high = 0.0;
	guint        i;

	if (listener == NULL || spec->n_axles == 0)
		return FALSE;
	lrg_entity3d_get_world_position (listener, at);
	for (i = 0; i < 3u; i++)
		way[i] = ((gdouble) at[0] - matrix[12]) * matrix[4 * i] + ((gdouble) at[1] - matrix[13]) * matrix[4 * i + 1] + ((gdouble) at[2] - matrix[14]) * matrix[4 * i + 2];
	for (i = 0; i < spec->n_axles; i++)
	{
		rear = MIN (rear, spec->axles[i].along);
		front = MAX (front, spec->axles[i].along);
		wide = MAX (wide, 0.55 * spec->axles[i].suspension.track);
		high = MAX (high, spec->axles[i].height);
	}
	return way[0] > rear - 0.2 && way[0] < front + 0.6 && fabs (way[2]) < wide && way[1] > high - 0.2 && way[1] < high + 2.6;
}

/* ==========================================================================
 * What the vehicle does
 * ========================================================================== */

static void
read_engine (LrgVehicleSoundComponent  *self,
             LrgMotorVehicle           *vehicle,
             const LrgMotorVehicleSpec *spec)
{
	const LrgCombustionSpec *engine = &spec->engine;
	LrgCombustionOutput      does;

	lrg_combustion_read (lrg_motor_vehicle_get_engine (vehicle), &does);
	self->now.rpm = (gfloat) does.rpm;
	self->now.running = does.running;
	self->now.boost = (gfloat) MAX (does.boost, 0.0) / 100.0f;
	self->now.load = 0.0f;
	if (!does.running)
		return;
	if (does.overrun)
		/* the faster the wheels turn it the more it holds back */
		self->now.load = -(gfloat) CLAMP ((does.rpm - engine->idle_rpm) / MAX (0.6 * (engine->limit_rpm - engine->idle_rpm), 1.0), 0.0, 1.0);
	else if (!does.limited)
		self->now.load = (gfloat) CLAMP (does.load, 0.0, 1.0);
}

/* The electric motor of an electric car or a hybrid. */
static void
read_motor (LrgVehicleSoundComponent  *self,
            LrgMotorVehicle           *vehicle,
            const LrgMotorVehicleSpec *spec)
{
	LrgMotorReading car;

	self->now.motor_rpm = 0.0f;
	self->now.motor_load = 0.0f;
	if (spec->power == LRG_MOTOR_POWER_COMBUSTION)
		return;
	lrg_motor_vehicle_read (vehicle, &car);
	self->now.motor_rpm = (gfloat) lrg_motor_vehicle_get_motor_rpm (vehicle);
	self->now.motor_load = (gfloat) CLAMP (car.motor_torque / MAX (spec->motor.peak_torque, 1e-3), -1.0, 1.0);
}

/* What the driver or its electrics have switched on, with that system or without. */
static void
read_switched (LrgVehicleSoundComponent *self,
               LrgEntity3D              *car)
{
	LrgComponent *is = lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	LrgCarReading now;
	gboolean      blinks;

	self->clicks = FALSE;
	self->horn = 0.0f;
	if (!lrg_motor_vehicle_component_read_car (LRG_MOTOR_VEHICLE_COMPONENT (is), &now))
		return;
	self->horn = (gfloat) now.lit[LRG_CAR_LOAD_HORN];
	blinks = now.lit[LRG_CAR_LOAD_LEFT] > 0.0 || now.lit[LRG_CAR_LOAD_RIGHT] > 0.0;
	self->clicks = blinks != self->blinks;
	self->blinks = blinks;
}

/* The wheels are shared out to the sounds in rows from front to back, each with a left
 * and a right one; a single sound has them all. */
static void
read_tires (LrgVehicleSoundComponent  *self,
            LrgMotorVehicle           *vehicle,
            const LrgMotorVehicleSpec *spec,
            const gfloat              *matrix)
{
	const guint     sides = self->tires > 1 ? 2 : 1;
	const guint     rows = CLAMP (self->tires / 2, 1, spec->n_axles);
	LrgMotorReading car;
	guint           i, k, n;

	lrg_motor_vehicle_read (vehicle, &car);
	self->now.n_tires = rows * sides;
	memset (self->tire, 0, sizeof self->tire);
	for (n = 0; n < self->now.n_tires; n++)
	{
		LrgVehicleSoundTireReading *all = &self->tire[n];
		gfloat                      beside[3] = { 0.0f, 0.1f, 0.0f }, rests[3] = { 0.0f, 0.1f, 0.0f };
		guint                       wheels = 0;

		for (i = 0; i < spec->n_axles; i++)
			for (k = 0; k < 2; k++)
			{
				const LrgMotorAxleSpec *axle = &spec->axles[i];
				LrgMotorWheel           is;
				LrgMotorGround          on;
				VehicleGround           ground;
				gfloat                  along, aside, load, slide;

				if (i * rows / spec->n_axles != n / sides || (sides > 1 && k != n % 2) || !lrg_motor_vehicle_get_wheel (vehicle, i, k, &is))
					continue;
				along = (gfloat) axle->along;
				aside = (k == 0 ? -0.5f : 0.5f) * (gfloat) axle->suspension.track;
				rests[0] += along;
				rests[2] += aside;
				wheels++;
				if (!lrg_motor_vehicle_get_ground (vehicle, i, k, &on))
					continue;
				_lrg_vehicle_part_judge_ground (&on, &ground);
				load = (gfloat) MAX (is.load, 0.0);
				slide = (gfloat) is.slide_speed;
				all->load += load;
				beside[0] += along * load;
				beside[2] += aside * load;
				/* a wheel that spins on the spot does not roll, nor one that is locked */
				all->speed += load * (gfloat) MIN (fabs (is.spin) * lrg_tire_get_radius (lrg_motor_vehicle_get_tire (vehicle, i, k)), fabs (car.speed));
				all->slide += load * slide * slide;
				all->roughness += load * ground.roughness;
				all->looseness += load * ground.looseness;
				all->wetness += load * ground.wetness;
			}
		if (all->load > 0.0f)
		{
			beside[0] /= all->load;
			beside[2] /= all->load;
			all->speed /= all->load;
			all->slide = sqrtf (all->slide / all->load);
			all->roughness /= all->load;
			all->looseness /= all->load;
			all->wetness /= all->load;
		}
		else if (wheels > 0)
		{
			beside[0] = rests[0] / (gfloat) wheels;
			beside[2] = rests[2] / (gfloat) wheels;
		}
		lrg_math3d_transform_point (matrix, beside, all->position);
	}
}

/* ==========================================================================
 * Playing it
 * ========================================================================== */

static void
play_engine (LrgVehicleSoundComponent  *self,
             const LrgMotorVehicleSpec *spec,
             LrgEntity3D               *car,
             const gfloat              *matrix,
             gfloat                     delta)
{
	Voice              *voice = &self->voices[VOICE_ENGINE];
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgCombustionSound *sound;
	gfloat              at[3];

	if (!is_wanted (self, voice, self->now.rpm > 1.0f, self->engine_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_combustion_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed)));
	sound = LRG_COMBUSTION_SOUND (voice->sound);
	lrg_combustion_sound_set_engine (sound, spec->engine.cylinders, (gfloat) spec->engine.displacement / 1000.0f, self->layout, self->bank_angle,
	                                 spec->engine.kind == LRG_COMBUSTION_KIND_DIESEL);
	lrg_combustion_sound_set_exhaust (sound, self->exhaust_length, self->silencer);
	if (spec->engine.boost > 0.0)
	{
		/* a guess: 100000 turns a minute for 2 l, slower as the wheel gets larger */
		const gfloat full = 100000.0f * powf (2.0f / MAX ((gfloat) spec->engine.displacement, 0.1f), 0.3f);

		lrg_combustion_sound_set_turbo (sound, self->now.boost, full * sqrtf (MIN (self->now.boost * 100.0f / (gfloat) spec->engine.boost, 1.5f)));
	}
	lrg_combustion_sound_set (sound, self->now.rpm, self->now.load, self->now.running);
	if (entity != car)
		lrg_entity3d_get_world_position (entity, at);
	else
	{
		/* the end of the exhaust, which is the loudest of it */
		const gfloat behind[3] = { (gfloat) spec->axles[spec->n_axles - 1].along - 0.6f, 0.3f, 0.0f };

		lrg_math3d_transform_point (matrix, behind, at);
	}
	place (self, voice, at, self->engine_volume);
}

static void
play_motor (LrgVehicleSoundComponent  *self,
            const LrgMotorVehicleSpec *spec,
            LrgEntity3D               *car,
            const gfloat              *matrix,
            gfloat                     delta)
{
	Voice            *voice = &self->voices[VOICE_MOTOR];
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgTractionSound *sound;
	gfloat            at[3];

	if (!is_wanted (self, voice, self->now.motor_rpm > 5.0f, self->motor_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_traction_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 200));
	sound = LRG_TRACTION_SOUND (voice->sound);
	/* that of a hybrid sits on the shaft of the gearbox and has no gear of its own */
	lrg_traction_sound_set_motor (sound, (gfloat) spec->motor.peak_power, 4, spec->power == LRG_MOTOR_POWER_ELECTRIC ? 27 : 0);
	lrg_traction_sound_set (sound, self->now.motor_rpm, self->now.motor_load);
	if (entity != car)
		lrg_entity3d_get_world_position (entity, at);
	else
	{
		/* between the wheels that it drives */
		gfloat middle[3] = { 0.0f, 0.35f, 0.0f };
		guint  i, n = 0;

		for (i = 0; i < spec->n_axles; i++)
			if (spec->axles[i].driven)
			{
				middle[0] += (gfloat) spec->axles[i].along;
				n++;
			}
		middle[0] /= (gfloat) MAX (n, 1);
		lrg_math3d_transform_point (matrix, middle, at);
	}
	place (self, voice, at, self->motor_volume);
}

static void
play_tires (LrgVehicleSoundComponent  *self,
            const LrgMotorVehicleSpec *spec,
            LrgEntity3D               *car,
            gfloat                     delta)
{
	guint i;

	for (i = 0; i < LRG_VEHICLE_SOUND_TIRES; i++)
	{
		const LrgVehicleSoundTireReading *is = &self->tire[i];
		Voice                            *voice = &self->voices[VOICE_TIRES + i];
		const LrgMotorAxleSpec           *axle;
		LrgTireSound                     *sound;

		if (!is_wanted (self, voice, i < self->now.n_tires && is->load > 0.0f && (is->speed > 0.05f || is->slide > 0.05f), self->tire_volume, delta) ||
		    i >= self->now.n_tires)
		{
			/* fewer sounds than a moment ago */
			hush (self, voice);
			continue;
		}
		if (voice->sound == NULL)
			voice->sound = G_OBJECT (lrg_tire_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 1 + i));
		sound = LRG_TIRE_SOUND (voice->sound);
		axle = &spec->axles[MIN ((i / 2) * spec->n_axles / MAX (self->now.n_tires / 2, 1), spec->n_axles - 1)];
		lrg_tire_sound_set_tire (sound, (gfloat) (axle->tire.rim_radius + axle->tire.sidewall), 0.3f * (gfloat) (axle->tire.tread_depth / NEW_TREAD));
		lrg_tire_sound_set_ground (sound, is->roughness, is->looseness, is->wetness);
		lrg_tire_sound_set (sound, is->speed, is->slide, is->load);
		place (self, voice, is->position, self->tire_volume);
	}
}

/* The hiss of the tire that loses most, and the bang when one bursts. */
static void
play_air (LrgVehicleSoundComponent  *self,
          const LrgMotorVehicleSpec *spec,
          LrgEntity3D               *car,
          const gfloat              *matrix,
          gfloat                     delta)
{
	Voice           *voice = &self->voices[VOICE_AIR];
	LrgComponent    *is = lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	GObject         *air = is != NULL ? lrg_motor_vehicle_component_get_system (LRG_MOTOR_VEHICLE_COMPONENT (is), LRG_VEHICLE_SYSTEM_TIRE_AIR) : NULL;
	LrgTireAirOutput now;
	LrgTireAirSpec   tires;
	gfloat           wheel[3], at[3];
	gboolean         bang;
	guint            i, most = 0;

	if (air == NULL)
	{
		self->counted = FALSE;
		hush (self, voice);
		return;
	}
	lrg_tire_air_read (LRG_TIRE_AIR (air), &now);
	/* a save may have fewer of them, which is no bang */
	bang = self->counted && now.bangs > self->bangs;
	self->bangs = now.bangs;
	self->counted = TRUE;
	for (i = 1; i < 2 * spec->n_axles; i++)
		if (now.leaving[i] > now.leaving[most])
			most = i;
	/* some 30 dB at 1 m: less is not heard beside a car */
	if (!is_wanted (self, voice, bang || now.leaving[most] > 1e-7, self->tire_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_tire_air_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 400));
	if (bang)
	{
		lrg_tire_air_get_spec (LRG_TIRE_AIR (air), &tires);
		lrg_tire_air_sound_bang (LRG_TIRE_AIR_SOUND (voice->sound), (gfloat) (tires.pressure[most / 2] * 1e3 * tires.volume[most / 2]));
	}
	lrg_tire_air_sound_set (LRG_TIRE_AIR_SOUND (voice->sound), (gfloat) now.leaving[most]);
	wheel[0] = (gfloat) spec->axles[most / 2].along;
	wheel[1] = (gfloat) spec->axles[most / 2].height;
	wheel[2] = (gfloat) spec->axles[most / 2].suspension.track * (most % 2 == 0 ? -0.5f : 0.5f);
	lrg_math3d_transform_point (matrix, wheel, at);
	place (self, voice, at, self->tire_volume);
}

/* What bends in a crash, and the panes that burst. */
static void
play_crash (LrgVehicleSoundComponent  *self,
            const LrgMotorVehicleSpec *spec,
            LrgEntity3D               *car,
            const gfloat              *matrix,
            gfloat                     delta)
{
	/* a windscreen cracks and stays; the areas are those of common cars */
	static const gchar *const panes[] = { "body/rear-window", "body/window-left", "body/window-right" };
	static const gfloat       areas[] = { 0.8f, 0.7f, 0.7f };
	Voice            *voice = &self->voices[VOICE_CRASH];
	LrgComponent     *is = lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	GObject          *system = lrg_motor_vehicle_component_get_system (LRG_MOTOR_VEHICLE_COMPONENT (is), LRG_VEHICLE_SYSTEM_CRUMPLE);
	LrgCrumpleLedger  ledger;
	gfloat            watts = 0.0f, area = 0.0f, front[3] = { 0.0f, 0.6f, 0.0f }, at[3];
	guint             gone = 0, i;

	if (system == NULL)
	{
		self->weighed = FALSE;
		hush (self, voice);
		return;
	}
	lrg_crumple_get_ledger (_lrg_car_crumple_get_frame (system), &ledger);
	for (i = 0; i < G_N_ELEMENTS (panes); i++)
		if (_lrg_car_crumple_get_broken (system, panes[i]) >= 0.5)
		{
			gone |= 1u << i;
			if ((self->panes & (1u << i)) == 0)
				area += areas[i];
		}
	/* a save may have been in another crash */
	if (self->weighed && ledger.bent > self->bent && delta > 0.0f)
		watts = (gfloat) ((ledger.bent - self->bent) / (gdouble) delta);
	if (!self->weighed)
		area = 0.0f;
	self->bent = ledger.bent;
	self->panes = gone;
	self->weighed = TRUE;
	if (!is_wanted (self, voice, watts > 1.0f || area > 0.0f, self->crash_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_crumple_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 500));
	lrg_crumple_sound_set (LRG_CRUMPLE_SOUND (voice->sound), watts);
	if (area > 0.0f)
		lrg_crumple_sound_shatter (LRG_CRUMPLE_SOUND (voice->sound), area);
	/* at the end that is shorter */
	front[0] = lrg_crumple_get_crush (_lrg_car_crumple_get_frame (system), 0) >= lrg_crumple_get_crush (_lrg_car_crumple_get_frame (system), 1)
	           ? (gfloat) spec->axles[0].along : (gfloat) spec->axles[spec->n_axles - 1].along;
	lrg_math3d_transform_point (matrix, front, at);
	place (self, voice, at, self->crash_volume);
}

static void
play_wind (LrgVehicleSoundComponent  *self,
           const LrgMotorVehicleSpec *spec,
           LrgEntity3D               *car,
           const gfloat              *matrix,
           gfloat                     delta)
{
	static const gfloat body[3] = { 0.0f, 1.0f, 0.0f };
	Voice              *voice = &self->voices[VOICE_WIND];
	gfloat              at[3];

	/* 60 dB for ten times the speed: slower than this nobody hears it */
	if (!is_wanted (self, voice, self->now.wind > 3.0f && spec->drag_area > 0.0, self->wind_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_tire_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 100));
	lrg_tire_sound_set_wind (LRG_TIRE_SOUND (voice->sound), self->now.wind, (gfloat) spec->drag_area);
	lrg_math3d_transform_point (matrix, body, at);
	place (self, voice, at, self->wind_volume);
}

static void
play_horn (LrgVehicleSoundComponent  *self,
           const LrgMotorVehicleSpec *spec,
           LrgEntity3D               *car,
           const gfloat              *matrix,
           gfloat                     delta)
{
	Voice       *voice = &self->voices[VOICE_HORN];
	const gfloat front[3] = { (gfloat) spec->axles[0].along + 0.6f, 0.45f, 0.0f };
	gfloat       at[3];
	LrgMotorVehicleDef *def;

	if (!is_wanted (self, voice, self->horn > 0.0f, self->horn_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_car_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 300));
	def = lrg_motor_vehicle_component_get_def (LRG_MOTOR_VEHICLE_COMPONENT (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT)));
	/* a guess: trucks have deeper ones */
	lrg_car_sound_set_pitch (LRG_CAR_SOUND (voice->sound), self->horn_pitch > 0.0f ? self->horn_pitch
	                                                       : def != NULL && lrg_motor_vehicle_def_get_mass (def, NULL, NULL) > TRUCK ? 300.0f : 400.0f);
	lrg_car_sound_set_horn (LRG_CAR_SOUND (voice->sound), self->horn);
	lrg_math3d_transform_point (matrix, front, at);
	place (self, voice, at, self->horn_volume);
}

/* The relay of the indicators, behind the dashboard. */
static void
play_relay (LrgVehicleSoundComponent  *self,
            const LrgMotorVehicleSpec *spec,
            LrgEntity3D               *car,
            const gfloat              *matrix,
            gfloat                     delta)
{
	Voice       *voice = &self->voices[VOICE_RELAY];
	const gfloat dash[3] = { (gfloat) spec->axles[0].along - 0.6f, 0.8f, 0.0f };
	gfloat       at[3];

	if (!is_wanted (self, voice, self->clicks, self->relay_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_car_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (car, self->seed) + 301));
	if (self->clicks)
		lrg_car_sound_click (LRG_CAR_SOUND (voice->sound), self->blinks);
	lrg_math3d_transform_point (matrix, dash, at);
	place (self, voice, at, self->relay_volume);
}

static void
lrg_vehicle_sound_component_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgVehicleSoundComponent *self = LRG_VEHICLE_SOUND_COMPONENT (component);
	LrgWorld3D               *world = lrg_component_get_world3d (component);
	LrgEntity3D              *car = NULL;
	LrgMotorVehicle          *vehicle = _lrg_vehicle_part_find (component, &car);
	LrgAirSoundComponent     *listens = world != NULL ? lrg_air_sound_component_find (world) : NULL;
	LrgAirSound              *system = listens != NULL && lrg_component_get_enabled (LRG_COMPONENT (listens)) ? lrg_air_sound_component_get_sound (listens) : NULL;
	LrgMotorVehicleSpec       spec;
	const gfloat             *matrix;

	self->asked = TRUE;
	self->there = vehicle != NULL;
	if (vehicle == NULL)
	{
		hush_all (self);
		memset (&self->now, 0, sizeof self->now);
		return;
	}
	if (self->system != system)
	{
		hush_all (self);
		self->system = system != NULL ? g_object_ref (system) : NULL;
	}
	lrg_motor_vehicle_get_spec (vehicle, &spec);
	matrix = lrg_entity3d_peek_world_matrix (car);
	self->inside = self->cabin_silence > 0.0f && is_inside (world, &spec, matrix);
	self->now.n_playing = 0;
	self->now.wind = (gfloat) lrg_motor_vehicle_get_air_speed (vehicle);
	play_air (self, &spec, car, matrix, delta);
	play_crash (self, &spec, car, matrix, delta);
	read_engine (self, vehicle, &spec);
	read_motor (self, vehicle, &spec);
	read_tires (self, vehicle, &spec, matrix);
	read_switched (self, car);
	play_engine (self, &spec, car, matrix, delta);
	play_motor (self, &spec, car, matrix, delta);
	play_tires (self, &spec, car, delta);
	play_wind (self, &spec, car, matrix, delta);
	play_horn (self, &spec, car, matrix, delta);
	play_relay (self, &spec, car, matrix, delta);
}

/* Who is switched off, or whose entity is, is not asked any more and cannot fall silent by
 * itself: the end of each picture sees that. */
static void
on_late (LrgWorld3D               *world,
         gfloat                    delta,
         LrgVehicleSoundComponent *self)
{
	(void) world;
	(void) delta;
	if (!self->asked && self->system != NULL)
		hush_all (self);
	self->asked = FALSE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
leave (LrgVehicleSoundComponent *self)
{
	hush_all (self);
	if (self->home != NULL)
		g_signal_handler_disconnect (self->home, self->late);
	self->home = NULL;
	self->late = 0;
	self->there = FALSE;
	memset (&self->now, 0, sizeof self->now);
}

static void
lrg_vehicle_sound_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	LrgVehicleSoundComponent *self = LRG_VEHICLE_SOUND_COMPONENT (component);

	leave (self);
	self->home = world;
	self->late = g_signal_connect (world, "late-updated", G_CALLBACK (on_late), self);
}

static void
lrg_vehicle_sound_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	leave (LRG_VEHICLE_SOUND_COMPONENT (component));
}

static void
lrg_vehicle_sound_component_dispose (GObject *object)
{
	leave (LRG_VEHICLE_SOUND_COMPONENT (object));
	G_OBJECT_CLASS (lrg_vehicle_sound_component_parent_class)->dispose (object);
}

static void
lrg_vehicle_sound_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgVehicleSoundComponent *self = LRG_VEHICLE_SOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ENGINE_VOLUME:
		g_value_set_float (value, self->engine_volume);
		break;
	case PROP_MOTOR_VOLUME:
		g_value_set_float (value, self->motor_volume);
		break;
	case PROP_TIRE_VOLUME:
		g_value_set_float (value, self->tire_volume);
		break;
	case PROP_WIND_VOLUME:
		g_value_set_float (value, self->wind_volume);
		break;
	case PROP_HORN_VOLUME:
		g_value_set_float (value, self->horn_volume);
		break;
	case PROP_HORN_PITCH:
		g_value_set_float (value, self->horn_pitch);
		break;
	case PROP_RELAY_VOLUME:
		g_value_set_float (value, self->relay_volume);
		break;
	case PROP_CRASH_VOLUME:
		g_value_set_float (value, self->crash_volume);
		break;
	case PROP_CABIN_SILENCE:
		g_value_set_float (value, self->cabin_silence);
		break;
	case PROP_LAYOUT:
		g_value_set_enum (value, self->layout);
		break;
	case PROP_BANK_ANGLE:
		g_value_set_float (value, self->bank_angle);
		break;
	case PROP_EXHAUST_LENGTH:
		g_value_set_float (value, self->exhaust_length);
		break;
	case PROP_SILENCER:
		g_value_set_float (value, self->silencer);
		break;
	case PROP_TIRES:
		g_value_set_uint (value, self->tires);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* The next picture brings it to the sounds. */
static void
lrg_vehicle_sound_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgVehicleSoundComponent *self = LRG_VEHICLE_SOUND_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_ENGINE_VOLUME:
		self->engine_volume = g_value_get_float (value);
		break;
	case PROP_MOTOR_VOLUME:
		self->motor_volume = g_value_get_float (value);
		break;
	case PROP_TIRE_VOLUME:
		self->tire_volume = g_value_get_float (value);
		break;
	case PROP_WIND_VOLUME:
		self->wind_volume = g_value_get_float (value);
		break;
	case PROP_HORN_VOLUME:
		self->horn_volume = g_value_get_float (value);
		break;
	case PROP_HORN_PITCH:
		self->horn_pitch = g_value_get_float (value);
		break;
	case PROP_RELAY_VOLUME:
		self->relay_volume = g_value_get_float (value);
		break;
	case PROP_CRASH_VOLUME:
		self->crash_volume = g_value_get_float (value);
		break;
	case PROP_CABIN_SILENCE:
		self->cabin_silence = g_value_get_float (value);
		break;
	case PROP_LAYOUT:
		self->layout = g_value_get_enum (value);
		break;
	case PROP_BANK_ANGLE:
		self->bank_angle = g_value_get_float (value);
		break;
	case PROP_EXHAUST_LENGTH:
		self->exhaust_length = g_value_get_float (value);
		break;
	case PROP_SILENCER:
		self->silencer = g_value_get_float (value);
		break;
	case PROP_TIRES:
		self->tires = g_value_get_uint (value);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_sound_component_class_init (LrgVehicleSoundComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_vehicle_sound_component_dispose;
	object_class->get_property = lrg_vehicle_sound_component_get_property;
	object_class->set_property = lrg_vehicle_sound_component_set_property;
	component_class->world_entered = lrg_vehicle_sound_component_world_entered;
	component_class->world_exited = lrg_vehicle_sound_component_world_exited;
	component_class->update = lrg_vehicle_sound_component_update;

	/**
	 * LrgVehicleSoundComponent:engine-volume:
	 *
	 * Of the engine with its exhaust. 1 is as loud as it is; 0 takes the sound out.
	 *
	 * Since: 0.46
	 */
	properties[PROP_ENGINE_VOLUME] = g_param_spec_float ("engine-volume", NULL, "Loudness of engine and exhaust, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:motor-volume:
	 *
	 * Of the electric motor of an electric car or a hybrid, with its gear and inverter.
	 *
	 * Since: 0.46
	 */
	properties[PROP_MOTOR_VOLUME] = g_param_spec_float ("motor-volume", NULL, "Loudness of the electric motor, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:tire-volume:
	 *
	 * Of rolling, squealing and gravel.
	 *
	 * Since: 0.46
	 */
	properties[PROP_TIRE_VOLUME] = g_param_spec_float ("tire-volume", NULL, "Loudness of the tires, 1: as they are, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:wind-volume:
	 *
	 * Of the air around the body.
	 *
	 * Since: 0.46
	 */
	properties[PROP_WIND_VOLUME] = g_param_spec_float ("wind-volume", NULL, "Loudness of the wind around the body, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:horn-volume:
	 *
	 * Of the horn. 1 is as loud as it is; 0 takes the sound out.
	 *
	 * Since: 0.48
	 */
	properties[PROP_HORN_VOLUME] = g_param_spec_float ("horn-volume", NULL, "Loudness of the horn, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:horn-pitch:
	 *
	 * Hz of the lower of its two tones; 0: 400, and 300 above 7.5 t.
	 *
	 * Since: 0.48
	 */
	properties[PROP_HORN_PITCH] = g_param_spec_float ("horn-pitch", NULL, "Hz of the lower tone of the horn, 0: by the mass of the vehicle", 0.0f, 1000.0f, 0.0f, rw);
	/**
	 * LrgVehicleSoundComponent:relay-volume:
	 *
	 * Of the relay that clicks as the indicators blink. 1 is as loud as it is; 0 takes the
	 * sound out.
	 *
	 * Since: 0.48
	 */
	properties[PROP_RELAY_VOLUME] = g_param_spec_float ("relay-volume", NULL, "Loudness of the relay of the indicators, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:crash-volume:
	 *
	 * Loudness of the body that folds and of panes that burst, while the vehicle has the
	 * system `crumple`: 1 as it is, 0 none.
	 *
	 * Since: 0.49
	 */
	properties[PROP_CRASH_VOLUME] = g_param_spec_float ("crash-volume", NULL, "Loudness of a body that folds and of panes that burst, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgVehicleSoundComponent:cabin-silence:
	 *
	 * How much of the vehicle's own sounds doors, floor and glass keep from who listens in
	 * it: dB at 500 Hz, 6 fewer for each octave below that and 6 more for each above, so that
	 * a hum is left. 25 is a good car, 10 one with its windows open. The relay of the
	 * indicators is inside as well, and stays as loud. 0: nothing is taken, as in an open car.
	 *
	 * Since: 0.48
	 */
	properties[PROP_CABIN_SILENCE] = g_param_spec_float ("cabin-silence", NULL, "What the cabin takes from sounds outside (dB at 500 Hz), 0: nothing", 0.0f, 60.0f, 0.0f, rw);
	/**
	 * LrgVehicleSoundComponent:layout:
	 *
	 * How the cylinders stand. How many there are is in the vehicle's file.
	 *
	 * Since: 0.46
	 */
	properties[PROP_LAYOUT] = g_param_spec_enum ("layout", NULL, "How the cylinders of the engine stand", LRG_TYPE_COMBUSTION_LAYOUT,
	                                             LRG_COMBUSTION_LAYOUT_INLINE, rw);
	/**
	 * LrgVehicleSoundComponent:bank-angle:
	 *
	 * Degrees between the banks of a V whose cylinders share crank pins; 0 fires evenly.
	 *
	 * Since: 0.46
	 */
	properties[PROP_BANK_ANGLE] = g_param_spec_float ("bank-angle", NULL, "Degrees between the banks of a V that shares crank pins; 0: fires evenly", 0.0f, 360.0f, 0.0f, rw);
	/**
	 * LrgVehicleSoundComponent:exhaust-length:
	 *
	 * m from the valves to the end of the pipe. A longer one rings lower.
	 *
	 * Since: 0.46
	 */
	properties[PROP_EXHAUST_LENGTH] = g_param_spec_float ("exhaust-length", NULL, "Metres from the valves to the end of the pipe", 0.3f, 12.0f, 3.5f, rw);
	/**
	 * LrgVehicleSoundComponent:silencer:
	 *
	 * How much its silencer takes: 0 is an open pipe, 1 the best there is.
	 *
	 * Since: 0.46
	 */
	properties[PROP_SILENCER] = g_param_spec_float ("silencer", NULL, "How much the silencer takes: 0 an open pipe, 1 the most", 0.0f, 1.0f, 0.8f, rw);
	/**
	 * LrgVehicleSoundComponent:tires:
	 *
	 * How many sounds the tires share. 1 has them all in one place, 2 one for each side,
	 * 4 one for each wheel of a car, and more are of use with more axles. An odd number
	 * counts as the even one below it. Each costs as much as an engine, so 1 is enough for
	 * cars far away.
	 *
	 * Since: 0.46
	 */
	properties[PROP_TIRES] = g_param_spec_uint ("tires", NULL, "How many sounds the tires share: 1, 2, 4 or more", 1, LRG_VEHICLE_SOUND_TIRES, 4, rw);
	/**
	 * LrgVehicleSoundComponent:seed:
	 *
	 * What is left to chance in its sounds follows from this and from the name of the
	 * vehicle's entity.
	 *
	 * Since: 0.46
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Another number makes another car of the same kind", 0, G_MAXUINT, 0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_vehicle_sound_component_init (LrgVehicleSoundComponent *self)
{
	self->engine_volume = 1.0f;
	self->motor_volume = 1.0f;
	self->tire_volume = 1.0f;
	self->wind_volume = 1.0f;
	self->horn_volume = 1.0f;
	self->relay_volume = 1.0f;
	self->crash_volume = 1.0f;
	self->layout = LRG_COMBUSTION_LAYOUT_INLINE;
	self->exhaust_length = 3.5f;
	self->silencer = 0.8f;
	self->tires = 4;
}

LrgVehicleSoundComponent *
lrg_vehicle_sound_component_new (void)
{
	return g_object_new (LRG_TYPE_VEHICLE_SOUND_COMPONENT, NULL);
}

gboolean
lrg_vehicle_sound_component_read (LrgVehicleSoundComponent *self,
                                  LrgVehicleSoundReading   *out)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SOUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	*out = self->now;
	return self->there;
}

gboolean
lrg_vehicle_sound_component_read_tire (LrgVehicleSoundComponent   *self,
                                       guint                       index,
                                       LrgVehicleSoundTireReading *out)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_SOUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (!self->there || index >= self->now.n_tires)
		return FALSE;
	*out = self->tire[index];
	return TRUE;
}
