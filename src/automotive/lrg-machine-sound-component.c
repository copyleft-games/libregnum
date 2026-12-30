/* lrg-machine-sound-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * After each step it reads the tracks and the pump of the machine, works out how fast an
 * engine turns that drives both, hands the numbers to its sounds and moves them.  The
 * sounds render on the audio thread and take the numbers from atomics, and the
 * air-sound3d of the level sees to walls, distance, Doppler, ears and films.  A sound
 * that has had nothing to say for a while is taken out and made anew when it has.
 *
 * Nothing here goes back to the machine: the speed of its pump is fixed, and that of the
 * engine that one hears is not.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-sound-component.h"
#include "../audio/lrg-audio-source.h"
#include "../core/lrg-math3d.h"
#include "../machine/lrg-hydraulics-private.h"
#include "../world3d/components/lrg-joint-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-combustion-sound.h"
#include "lrg-hydraulic-sound.h"
#include "lrg-machine-parts-private.h"
#include "lrg-machine-sound-component.h"
#include "lrg-track-drive-component.h"
#include "lrg-track-sound.h"
#include "lrg-vehicle-part-private.h"

#define ONE_PASCAL 93.9794f     /* dB */
#define LINGER     1.0f         /* s that a sound without anything to say stays */
#define SEARCH     0.5f         /* s until a part that is missing is looked for again */

/* the engine; all but the droop are guesses */
#define DROOP      0.08f        /* of its speed that it loses with all its load */
#define SPARE      1.25f        /* its power against what it drives at most */
#define PER_LITRE  18.0f        /* kW */
#define FEELS      0.15f        /* s in which its load is felt */
#define FOLLOWS    0.35f        /* s in which its speed follows */
#define PICKS_UP   1.0f         /* s from idle to its working speed at best, and back */
#define FALLS      1.6f
#define CRANKS     0.9f         /* s that the starter turns it */
#define STARTER    200.0f       /* turns a minute, by the starter */
#define DIES       450.0f       /* below that LrgCombustionSound hears a starter */
#define BOOST      0.6f         /* bar with all its load */

/* the oil; guesses as well */
#define STANDS_BY  2.5e6f       /* Pa that a pump keeps while nobody asks for oil */
#define MARGIN     2e6f         /* Pa that it keeps above what is needed */
#define TRACK_OIL  3.5e7f       /* Pa in a track's motor that pulls as hard as it can */
#define TRACK_RPM  3000.0f      /* of that motor at the most speed of the track */
#define SWING_RPM  2000.0f      /* of the motor of the swing, at SWING rad/s */
#define SWING      1.2f
#define SWINGS     0.3f         /* of its torque that a swing takes, on average */

/* what may be heard at one place */
typedef struct
{
	GObject *sound;             /* NULL while it is not playing */
	guint    voice;
	gfloat   silent;            /* s */
} Voice;

enum
{
	VOICE_ENGINE,
	VOICE_OIL,
	VOICE_TRACKS,
	N_VOICES = VOICE_TRACKS + 2
};

struct _LrgMachineSoundComponent
{
	LrgComponent                parent_instance;

	gfloat                     engine_volume;
	gfloat                     hydraulic_volume;
	gfloat                     track_volume;
	gboolean                   running;
	guint                      cylinders;
	gfloat                     displacement;
	gfloat                     power;
	gfloat                     idle_rpm;
	gfloat                     governed_rpm;
	gfloat                     idle_after;
	gfloat                     exhaust_length;
	gfloat                     silencer;
	gfloat                     shoe_pitch;
	guint                      seed;

	LrgAirSound                *system;     /* that its voices are in */
	Voice                       voices[N_VOICES];
	LrgWorld3D                 *home;       /* while in it */
	gulong                      late;
	gboolean                    asked;      /* since the last picture */

	/* the machine, weak: a game may take any of it away */
	LrgTrackDriveComponent     *drive;
	LrgHydraulicsComponent     *oil;
	LrgJointComponent          *swing;
	LrgMachinePartsComponent   *parts;
	LrgEntity3D                *pipe;       /* where the gas comes out */
	gfloat                      searched;   /* s since */

	/* the engine */
	gboolean                    begun;      /* it is known how it does */
	gfloat                      rpm;
	gfloat                      load;       /* as it is felt */
	gfloat                      fuel;
	gfloat                      rests;      /* s since a lever was moved */
	gfloat                      cranks;     /* s that the starter has turned it */
	gboolean                    fires;

	gboolean                    there;      /* a machine */
	LrgMachineSoundReading      now;
	LrgMachineSoundTrackReading track[2];
	gfloat                      motors[3];  /* turns a minute: left, right, swing */
	gfloat                      watts[3];
	gfloat                      most;       /* W that its pumps take at most */
};

G_DEFINE_FINAL_TYPE (LrgMachineSoundComponent, lrg_machine_sound_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_ENGINE_VOLUME,
	PROP_HYDRAULIC_VOLUME,
	PROP_TRACK_VOLUME,
	PROP_RUNNING,
	PROP_CYLINDERS,
	PROP_DISPLACEMENT,
	PROP_POWER,
	PROP_IDLE_RPM,
	PROP_GOVERNED_RPM,
	PROP_IDLE_AFTER,
	PROP_EXHAUST_LENGTH,
	PROP_SILENCER,
	PROP_SHOE_PITCH,
	PROP_SEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Voices
 * ========================================================================== */

static void
hush (LrgMachineSoundComponent *self,
      Voice                    *voice)
{
	if (voice->voice != 0 && self->system != NULL)
		lrg_air_sound_stop (self->system, voice->voice);
	voice->voice = 0;
	voice->silent = 0.0f;
	g_clear_object (&voice->sound);
}

static void
hush_all (LrgMachineSoundComponent *self)
{
	guint i;

	for (i = 0; i < N_VOICES; i++)
		hush (self, &self->voices[i]);
	g_clear_object (&self->system);
	self->now.n_playing = 0;
}

/* Whether the sound of a voice is wanted, now or since a moment ago. */
static gboolean
is_wanted (LrgMachineSoundComponent *self,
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
place (LrgMachineSoundComponent *self,
       Voice                    *voice,
       const gfloat             *at,
       gfloat                    volume)
{
	if (voice->voice != 0 && lrg_air_sound_is_playing (self->system, voice->voice))
		lrg_air_sound_move (self->system, voice->voice, at, NULL);
	else
		voice->voice = lrg_air_sound_play_source (self->system, LRG_AUDIO_SOURCE (voice->sound), ONE_PASCAL, at);
	if (voice->voice == 0)
		return;
	lrg_air_sound_set_gain (self->system, voice->voice, volume);
	self->now.n_playing++;
}

/* ==========================================================================
 * Finding the machine
 * ========================================================================== */

/* A joint with a motor is a swing; one without is a hinge that cylinders move. */
static gboolean
fits (LrgComponent *component,
      GType         type)
{
	gfloat most;

	if (component == NULL)
		return FALSE;
	if (type != LRG_TYPE_JOINT_COMPONENT)
		return TRUE;
	lrg_joint_component_get_motor (LRG_JOINT_COMPONENT (component), NULL, &most);
	return most > 0.0f;
}

static gpointer
find_below (LrgEntity3D *entity,
            GType        type)
{
	LrgComponent *here = lrg_entity3d_get_component (entity, type);
	const guint   n = lrg_entity3d_get_n_children (entity);
	guint         i;

	if (fits (here, type))
		return here;
	for (i = 0; i < n; i++)
	{
		gpointer found = find_below (lrg_entity3d_get_child (entity, i), type);

		if (found != NULL)
			return found;
	}
	return NULL;
}

/* On the entity itself, on the nearest one above it, or on one below it */
static gpointer
find_part (LrgEntity3D *entity,
           GType        type)
{
	LrgEntity3D *above;

	for (above = entity; above != NULL; above = lrg_entity3d_get_parent (above))
	{
		LrgComponent *here = lrg_entity3d_get_component (above, type);

		if (fits (here, type))
			return here;
	}
	return find_below (entity, type);
}

/* The entity of a part, NULL when it has left the level */
static LrgEntity3D *
get_place (LrgMachineSoundComponent *self,
           gpointer                  part)
{
	LrgEntity3D *entity = part != NULL ? lrg_component_get_entity (part) : NULL;

	return entity != NULL && lrg_entity3d_get_world (entity) == self->home ? entity : NULL;
}

/* The entity that carries the machine */
static LrgEntity3D *
get_machine (LrgMachineSoundComponent *self)
{
	LrgEntity3D *entity = get_place (self, self->drive);

	return entity != NULL ? entity : get_place (self, self->oil);
}

static void
forget_machine (LrgMachineSoundComponent *self)
{
	g_clear_weak_pointer (&self->drive);
	g_clear_weak_pointer (&self->oil);
	g_clear_weak_pointer (&self->swing);
	g_clear_weak_pointer (&self->parts);
	g_clear_weak_pointer (&self->pipe);
	self->searched = SEARCH;
}

/* Looks for what is missing, now and then: a level may still be putting it together, and
 * most machines lack some of it. */
static void
search (LrgMachineSoundComponent *self,
        gfloat                    delta)
{
	LrgEntity3D *own = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D *machine;

	if ((self->drive != NULL && get_place (self, self->drive) == NULL) || (self->oil != NULL && get_place (self, self->oil) == NULL))
		forget_machine (self);
	self->searched += delta;
	if ((self->drive != NULL && self->oil != NULL && self->swing != NULL && self->parts != NULL && self->pipe != NULL) || self->searched < SEARCH || own == NULL)
		return;
	self->searched = 0.0f;
	if (self->drive == NULL)
		g_set_weak_pointer (&self->drive, find_part (own, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	if (self->oil == NULL)
		g_set_weak_pointer (&self->oil, find_part (own, LRG_TYPE_HYDRAULICS_COMPONENT));
	machine = get_machine (self);
	if (machine == NULL)
		return;
	/* from a part of the machine the other one may be below neither */
	if (self->drive == NULL)
		g_set_weak_pointer (&self->drive, find_below (machine, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	if (self->oil == NULL)
		g_set_weak_pointer (&self->oil, find_below (machine, LRG_TYPE_HYDRAULICS_COMPONENT));
	machine = get_machine (self);
	if (self->swing == NULL)
		g_set_weak_pointer (&self->swing, find_below (machine, LRG_TYPE_JOINT_COMPONENT));
	if (self->parts == NULL)
		g_set_weak_pointer (&self->parts, find_below (machine, LRG_TYPE_MACHINE_PARTS_COMPONENT));
	if (self->pipe == NULL)
		g_set_weak_pointer (&self->pipe, lrg_entity3d_find_child (machine, "exhaust", TRUE));
}

/* ==========================================================================
 * What the machine does
 * ========================================================================== */

static void
read_tracks (LrgMachineSoundComponent *self,
             LrgTrackDrive            *drive,
             const LrgTrackSpec       *spec,
             const gfloat             *matrix)
{
	LrgTrackReading is[2];
	gdouble         turns;
	guint           side, i;

	self->now.n_tracks = 2;
	(void) lrg_track_drive_read (drive, 0, &is[0]);
	(void) lrg_track_drive_read (drive, 1, &is[1]);
	/* the ends of the tracks are dragged sideways as it turns */
	turns = (is[1].goes - is[0].goes) / spec->gauge * 0.5 * spec->length;
	for (side = 0; side < 2; side++)
	{
		LrgMachineSoundTrackReading *out = &self->track[side];
		const gfloat                 beside[3] = { (gfloat) spec->along, 0.3f, (side == 0 ? -0.5f : 0.5f) * (gfloat) spec->gauge };
		const gdouble                spins = is[side].load > 0.0 ? is[side].belt - is[side].goes : 0.0;
		const gdouble                watts = MAX (is[side].power, 0.0);
		guint                        down = 0, hard = 0;

		for (i = 0; i < spec->rollers; i++)
		{
			LrgTrackPlace place;

			if (!lrg_track_drive_get_place (drive, side, i, &place))
				continue;
			down++;
			hard += place.soil == G_MAXUINT;
		}
		lrg_math3d_transform_point (matrix, beside, out->position);
		out->speed = (gfloat) fabs (is[side].belt);
		out->slide = down > 0 ? (gfloat) sqrt (turns * turns + spins * spins) : 0.0f;
		out->load = (gfloat) MAX (is[side].load, 0.0);
		out->hardness = down > 0 ? (gfloat) hard / (gfloat) down : 1.0f;
		self->now.tracks += (gfloat) watts;
		self->motors[side] = TRACK_RPM * (gfloat) MIN (fabs (is[side].belt) / MAX (spec->speed, 0.01), 2.0);
		self->watts[side] = (gfloat) fabs (is[side].power);
		/* a pump of its own feeds each track; the one that works harder is heard */
		if (spec->pull > 0.0)
			self->now.pressure = MAX (self->now.pressure, TRACK_OIL * (gfloat) MIN (fabs (is[side].power) / MAX (fabs (is[side].belt), 0.05) / (0.5 * spec->pull), 1.0));
	}
}

/* Whether anybody works with the machine. */
static gboolean
read_oil (LrgMachineSoundComponent *self,
          LrgHydraulicsComponent   *oil,
          HydraulicsPumpState      *pump)
{
	(void) _lrg_hydraulics_component_read_pump (oil, pump);
	self->now.pump = (gfloat) pump->watts;
	self->now.relief = (gfloat) pump->relief;
	if (pump->asked)
		self->now.pressure = MAX (self->now.pressure, (gfloat) pump->needs + MARGIN);
	return pump->asked;
}

static gboolean
read_swing (LrgMachineSoundComponent *self)
{
	gfloat speed = 0.0f, most = 0.0f;

	if (get_place (self, self->swing) != NULL && lrg_component_get_enabled (LRG_COMPONENT (self->swing)))
		lrg_joint_component_get_motor (self->swing, &speed, &most);
	speed = most > 0.0f ? fabsf (speed) : 0.0f;
	self->motors[2] = SWING_RPM * MIN (speed / SWING, 2.0f);
	self->watts[2] = SWINGS * most * speed;
	self->now.pump += self->watts[2];
	return speed > 0.0f;
}

/* How fast the engine turns after @delta, and what it burns for that. */
static void
run_engine (LrgMachineSoundComponent *self,
            gfloat                    delta,
            gboolean                  on,
            gboolean                  worked,
            gfloat                    power)
{
	const gfloat governed = MAX (self->governed_rpm, self->idle_rpm);
	gfloat       goal, step;

	self->rests = worked ? 0.0f : MIN (self->rests + delta, 1e6f);
	if (!self->begun)
	{
		/* who comes to it finds it running, and nobody at the levers */
		self->begun = TRUE;
		self->fires = on;
		self->rests = worked ? 0.0f : 1e6f;
		self->cranks = 0.0f;
		self->load = 0.0f;
		self->rpm = !on ? 0.0f : worked || self->idle_after <= 0.0f ? governed : self->idle_rpm;
	}
	self->now.idles = on && self->idle_after > 0.0f && self->rests >= self->idle_after;
	if (!on)
	{
		self->fires = FALSE;
		self->cranks = 0.0f;
		self->load = self->fuel = 0.0f;
		self->rpm *= expf (-delta / 0.6f);
		/* the last turn is over its compression or not at all */
		if (self->rpm < DIES)
			self->rpm = 0.0f;
		return;
	}
	if (!self->fires)
	{
		self->load = self->fuel = 0.0f;
		self->cranks += delta;
		/* one that still turns fast enough catches by itself */
		if (self->rpm < DIES && self->cranks < CRANKS)
		{
			self->rpm = STARTER;
			return;
		}
		self->rpm = MAX (self->rpm, DIES);
		self->fires = TRUE;
	}
	step = MIN ((self->now.tracks + self->now.pump) / power, 1.0f);
	self->load += (step - self->load) * (1.0f - expf (-delta / FEELS));
	goal = self->now.idles ? self->idle_rpm : governed * (1.0f - DROOP * self->load);
	step = (goal - self->rpm) * (1.0f - expf (-delta / FOLLOWS));
	self->rpm += CLAMP (step, -(governed - self->idle_rpm + 100.0f) * delta / FALLS, (governed - self->idle_rpm + 100.0f) * delta / PICKS_UP);
	/* it burns more to get faster, and nothing while it falls */
	self->fuel = CLAMP (self->load + 5.0f * (goal - self->rpm) / governed, 0.0f, 1.0f);
}

/* ==========================================================================
 * Playing it
 * ========================================================================== */

static void
play_engine (LrgMachineSoundComponent *self,
             LrgEntity3D              *machine,
             const gfloat             *matrix,
             gfloat                    power,
             gfloat                    delta)
{
	static const gfloat above[3] = { 0.5f, 2.0f, 0.0f };
	Voice              *voice = &self->voices[VOICE_ENGINE];
	LrgEntity3D        *own = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat        litres = self->displacement > 0.0f ? self->displacement : CLAMP (power * 1e-3f / PER_LITRE, 0.2f, 200.0f);
	LrgCombustionSound *sound;
	gfloat              at[3];

	if (!is_wanted (self, voice, self->now.rpm > 1.0f, self->engine_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_combustion_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (machine, self->seed)));
	sound = LRG_COMBUSTION_SOUND (voice->sound);
	lrg_combustion_sound_set_engine (sound, self->cylinders, litres / 1000.0f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, TRUE);
	lrg_combustion_sound_set_exhaust (sound, self->exhaust_length, self->silencer);
	/* as in vehicle-sound3d: 100000 turns a minute for 2 l, slower as the wheel gets larger */
	lrg_combustion_sound_set_turbo (sound, BOOST * self->fuel, 100000.0f * powf (2.0f / litres, 0.3f) * sqrtf (self->fuel) * self->now.rpm / MAX (self->governed_rpm, 1.0f));
	lrg_combustion_sound_set (sound, self->now.rpm, self->fuel, self->now.running);
	if (own != machine)
		lrg_entity3d_get_world_position (own, at);
	else if (self->pipe != NULL && lrg_entity3d_get_world (self->pipe) == self->home)
		lrg_entity3d_get_world_position (self->pipe, at);
	else
		lrg_math3d_transform_point (matrix, above, at);
	place (self, voice, at, self->engine_volume);
}

static void
play_oil (LrgMachineSoundComponent *self,
          LrgEntity3D              *machine,
          const gfloat             *matrix,
          gfloat                    delta)
{
	static const gfloat inside[3] = { 0.0f, 1.0f, 0.0f };
	Voice              *voice = &self->voices[VOICE_OIL];
	LrgHydraulicSound  *sound;
	gfloat              at[3];
	guint               i;

	if (!is_wanted (self, voice, self->now.rpm > 1.0f, self->hydraulic_volume, delta))
		return;
	if (voice->sound == NULL)
		voice->sound = G_OBJECT (lrg_hydraulic_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (machine, self->seed) + 1));
	sound = LRG_HYDRAULIC_SOUND (voice->sound);
	lrg_hydraulic_sound_set_pump (sound, 9, self->most);
	lrg_hydraulic_sound_set (sound, self->now.rpm, self->now.pressure, self->now.relief);
	for (i = 0; i < G_N_ELEMENTS (self->motors); i++)
		lrg_hydraulic_sound_set_motor (sound, i, self->motors[i], self->watts[i]);
	lrg_math3d_transform_point (matrix, inside, at);
	place (self, voice, at, self->hydraulic_volume);
}

static void
play_tracks (LrgMachineSoundComponent *self,
             LrgEntity3D              *machine,
             const LrgTrackSpec       *spec,
             gfloat                    delta)
{
	gfloat pitch = 0.0f;
	guint  shoes = 0, side;

	if (self->now.n_tracks > 0 && (self->parts == NULL || !_lrg_machine_parts_component_get_chain (self->parts, &pitch, &shoes)))
	{
		/* a guess: 13 shoes on the ground, and the chain 3.2 times as long as that */
		pitch = CLAMP ((gfloat) spec->length / 13.0f, 0.03f, 1.0f);
		shoes = 42;
	}
	if (self->shoe_pitch > 0.0f)
		pitch = self->shoe_pitch;
	for (side = 0; side < 2; side++)
	{
		LrgMachineSoundTrackReading *is = &self->track[side];
		Voice                       *voice = &self->voices[VOICE_TRACKS + side];
		LrgTrackSound               *sound;

		is->clanks = pitch > 0.0f ? is->speed / pitch : 0.0f;
		if (!is_wanted (self, voice, self->now.n_tracks > 0 && is->speed > 0.02f, self->track_volume, delta))
			continue;
		if (self->now.n_tracks == 0)
		{
			hush (self, voice);
			continue;
		}
		if (voice->sound == NULL)
			voice->sound = G_OBJECT (lrg_track_sound_new (LRG_AIR_PULSE_RATE, _lrg_vehicle_part_get_seed (machine, self->seed) + 2 + side));
		sound = LRG_TRACK_SOUND (voice->sound);
		lrg_track_sound_set_chain (sound, pitch, (gfloat) spec->width, shoes);
		lrg_track_sound_set_ground (sound, is->hardness);
		/* one that stands still shivers a little on its springs */
		lrg_track_sound_set (sound, is->speed > 0.02f ? is->speed : 0.0f, is->load, is->slide);
		place (self, voice, is->position, self->track_volume);
	}
}

static void
lrg_machine_sound_component_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgMachineSoundComponent *self = LRG_MACHINE_SOUND_COMPONENT (component);
	LrgWorld3D               *world = lrg_component_get_world3d (component);
	LrgAirSoundComponent     *listens = world != NULL ? lrg_air_sound_component_find (world) : NULL;
	LrgAirSound              *system = listens != NULL && lrg_component_get_enabled (LRG_COMPONENT (listens)) ? lrg_air_sound_component_get_sound (listens) : NULL;
	LrgTrackDrive            *drive = NULL;
	LrgHydraulicsComponent   *oil = NULL;
	HydraulicsPumpState       pump;
	LrgTrackSpec              spec;
	LrgEntity3D              *machine;
	const gfloat             *matrix;
	gboolean                  worked = FALSE;
	gfloat                    power;

	self->asked = TRUE;
	search (self, delta);
	if (self->drive != NULL && lrg_component_get_enabled (LRG_COMPONENT (self->drive)))
		drive = lrg_track_drive_component_get_drive (self->drive);
	if (self->oil != NULL && lrg_component_get_enabled (LRG_COMPONENT (self->oil)) && lrg_hydraulics_component_get_circuit (self->oil) != NULL)
		oil = self->oil;
	machine = drive != NULL ? lrg_component_get_entity (LRG_COMPONENT (self->drive)) : oil != NULL ? lrg_component_get_entity (LRG_COMPONENT (oil)) : NULL;
	self->there = machine != NULL;
	memset (&self->now, 0, sizeof self->now);
	memset (self->track, 0, sizeof self->track);
	if (machine == NULL)
	{
		hush_all (self);
		self->begun = FALSE;
		return;
	}
	if (self->system != system)
	{
		hush_all (self);
		self->system = system != NULL ? g_object_ref (system) : NULL;
	}

	memset (&spec, 0, sizeof spec);
	memset (&pump, 0, sizeof pump);
	memset (self->motors, 0, sizeof self->motors);
	memset (self->watts, 0, sizeof self->watts);
	matrix = lrg_entity3d_peek_world_matrix (machine);
	self->now.pressure = STANDS_BY;
	if (drive != NULL)
	{
		gdouble left, right;

		lrg_track_drive_get_spec (drive, &spec);
		read_tracks (self, drive, &spec, matrix);
		lrg_track_drive_get_levers (drive, &left, &right);
		worked = left != 0.0 || right != 0.0;
	}
	if (oil != NULL && read_oil (self, oil, &pump))
		worked = TRUE;
	if (read_swing (self))
		worked = TRUE;
	self->most = (gfloat) MAX (MAX (spec.power, pump.most), 1e3);
	power = self->power > 0.0f ? 1e3f * self->power : SPARE * self->most;
	run_engine (self, delta, self->running && (oil == NULL || pump.running), worked, power);
	self->now.rpm = self->rpm;
	self->now.load = self->load;
	self->now.running = self->fires;

	play_engine (self, machine, matrix, power, delta);
	play_oil (self, machine, matrix, delta);
	play_tracks (self, machine, &spec, delta);
}

/* Who is switched off, or whose entity is, is not asked any more and cannot fall silent by
 * itself: the end of each picture sees that. */
static void
on_late (LrgWorld3D               *world,
         gfloat                    delta,
         LrgMachineSoundComponent *self)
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
leave (LrgMachineSoundComponent *self)
{
	hush_all (self);
	forget_machine (self);
	if (self->home != NULL)
		g_signal_handler_disconnect (self->home, self->late);
	self->home = NULL;
	self->late = 0;
	self->there = FALSE;
	self->begun = FALSE;
	memset (&self->now, 0, sizeof self->now);
	memset (self->track, 0, sizeof self->track);
}

static void
lrg_machine_sound_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	LrgMachineSoundComponent *self = LRG_MACHINE_SOUND_COMPONENT (component);

	leave (self);
	self->home = world;
	self->late = g_signal_connect (world, "late-updated", G_CALLBACK (on_late), self);
}

static void
lrg_machine_sound_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	(void) world;
	leave (LRG_MACHINE_SOUND_COMPONENT (component));
}

static void
lrg_machine_sound_component_dispose (GObject *object)
{
	leave (LRG_MACHINE_SOUND_COMPONENT (object));
	G_OBJECT_CLASS (lrg_machine_sound_component_parent_class)->dispose (object);
}

static void
lrg_machine_sound_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgMachineSoundComponent *self = LRG_MACHINE_SOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ENGINE_VOLUME:
		g_value_set_float (value, self->engine_volume);
		break;
	case PROP_HYDRAULIC_VOLUME:
		g_value_set_float (value, self->hydraulic_volume);
		break;
	case PROP_TRACK_VOLUME:
		g_value_set_float (value, self->track_volume);
		break;
	case PROP_RUNNING:
		g_value_set_boolean (value, self->running);
		break;
	case PROP_CYLINDERS:
		g_value_set_uint (value, self->cylinders);
		break;
	case PROP_DISPLACEMENT:
		g_value_set_float (value, self->displacement);
		break;
	case PROP_POWER:
		g_value_set_float (value, self->power);
		break;
	case PROP_IDLE_RPM:
		g_value_set_float (value, self->idle_rpm);
		break;
	case PROP_GOVERNED_RPM:
		g_value_set_float (value, self->governed_rpm);
		break;
	case PROP_IDLE_AFTER:
		g_value_set_float (value, self->idle_after);
		break;
	case PROP_EXHAUST_LENGTH:
		g_value_set_float (value, self->exhaust_length);
		break;
	case PROP_SILENCER:
		g_value_set_float (value, self->silencer);
		break;
	case PROP_SHOE_PITCH:
		g_value_set_float (value, self->shoe_pitch);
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
lrg_machine_sound_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgMachineSoundComponent *self = LRG_MACHINE_SOUND_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_ENGINE_VOLUME:
		self->engine_volume = g_value_get_float (value);
		break;
	case PROP_HYDRAULIC_VOLUME:
		self->hydraulic_volume = g_value_get_float (value);
		break;
	case PROP_TRACK_VOLUME:
		self->track_volume = g_value_get_float (value);
		break;
	case PROP_RUNNING:
		self->running = g_value_get_boolean (value);
		break;
	case PROP_CYLINDERS:
		self->cylinders = g_value_get_uint (value);
		break;
	case PROP_DISPLACEMENT:
		self->displacement = g_value_get_float (value);
		break;
	case PROP_POWER:
		self->power = g_value_get_float (value);
		break;
	case PROP_IDLE_RPM:
		self->idle_rpm = g_value_get_float (value);
		break;
	case PROP_GOVERNED_RPM:
		self->governed_rpm = g_value_get_float (value);
		break;
	case PROP_IDLE_AFTER:
		self->idle_after = g_value_get_float (value);
		break;
	case PROP_EXHAUST_LENGTH:
		self->exhaust_length = g_value_get_float (value);
		break;
	case PROP_SILENCER:
		self->silencer = g_value_get_float (value);
		break;
	case PROP_SHOE_PITCH:
		self->shoe_pitch = g_value_get_float (value);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_machine_sound_component_class_init (LrgMachineSoundComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_machine_sound_component_dispose;
	object_class->get_property = lrg_machine_sound_component_get_property;
	object_class->set_property = lrg_machine_sound_component_set_property;
	component_class->world_entered = lrg_machine_sound_component_world_entered;
	component_class->world_exited = lrg_machine_sound_component_world_exited;
	component_class->update = lrg_machine_sound_component_update;

	/**
	 * LrgMachineSoundComponent:engine-volume:
	 *
	 * Of the diesel with its exhaust. 1 is as loud as it is; 0 takes the sound out.
	 *
	 * Since: 0.47
	 */
	properties[PROP_ENGINE_VOLUME] = g_param_spec_float ("engine-volume", NULL, "Loudness of engine and exhaust, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgMachineSoundComponent:hydraulic-volume:
	 *
	 * Of the pump, the motors of tracks and swing, and the relief valve.
	 *
	 * Since: 0.47
	 */
	properties[PROP_HYDRAULIC_VOLUME] = g_param_spec_float ("hydraulic-volume", NULL, "Loudness of pump, motors and relief valve, 1: as it is, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgMachineSoundComponent:track-volume:
	 *
	 * Of the shoes, the rollers and the pins.
	 *
	 * Since: 0.47
	 */
	properties[PROP_TRACK_VOLUME] = g_param_spec_float ("track-volume", NULL, "Loudness of the tracks, 1: as they are, 0: none", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgMachineSoundComponent:running:
	 *
	 * Whether the engine runs. Set to %TRUE in a game that goes on, a starter whirrs for a
	 * moment first. It is off as well while the pump of the machine's `hydraulics3d` is. Only
	 * the sound follows: what stands or drives is said to the machine itself.
	 *
	 * Since: 0.47
	 */
	properties[PROP_RUNNING] = g_param_spec_boolean ("running", NULL, "The engine runs", TRUE, rw);
	/**
	 * LrgMachineSoundComponent:cylinders:
	 *
	 * Of the engine. They stand in a row.
	 *
	 * Since: 0.47
	 */
	properties[PROP_CYLINDERS] = g_param_spec_uint ("cylinders", NULL, "Of the engine, in a row", 1, LRG_COMBUSTION_SOUND_CYLINDERS, 6, rw);
	/**
	 * LrgMachineSoundComponent:displacement:
	 *
	 * Litres. 0 takes one for each 18 kW of its power.
	 *
	 * Since: 0.47
	 */
	properties[PROP_DISPLACEMENT] = g_param_spec_float ("displacement", NULL, "Of the engine (l), 0: by its power", 0.0f, 200.0f, 0.0f, rw);
	/**
	 * LrgMachineSoundComponent:power:
	 *
	 * kW that the engine has. 0 takes a quarter more than the tracks or the pump need at
	 * most, whichever is more.
	 *
	 * Since: 0.47
	 */
	properties[PROP_POWER] = g_param_spec_float ("power", NULL, "Of the engine (kW), 0: by what it drives", 0.0f, 10000.0f, 0.0f, rw);
	/**
	 * LrgMachineSoundComponent:idle-rpm:
	 *
	 * Turns a minute while nobody works with it.
	 *
	 * Since: 0.47
	 */
	properties[PROP_IDLE_RPM] = g_param_spec_float ("idle-rpm", NULL, "Turns a minute without work", 300.0f, 3000.0f, 800.0f, rw);
	/**
	 * LrgMachineSoundComponent:governed-rpm:
	 *
	 * Turns a minute that its governor holds while it works; 8 % less with all its load.
	 *
	 * Since: 0.47
	 */
	properties[PROP_GOVERNED_RPM] = g_param_spec_float ("governed-rpm", NULL, "Turns a minute at work", 300.0f, 5000.0f, 1900.0f, rw);
	/**
	 * LrgMachineSoundComponent:idle-after:
	 *
	 * Seconds without a lever out of its middle after which the engine falls back to idle. 0
	 * keeps it at its working speed.
	 *
	 * Since: 0.47
	 */
	properties[PROP_IDLE_AFTER] = g_param_spec_float ("idle-after", NULL, "Falls back to idle after this time without a lever moved (s), 0: never", 0.0f, 3600.0f, 4.0f, rw);
	/**
	 * LrgMachineSoundComponent:exhaust-length:
	 *
	 * m from the valves to the end of the pipe. A longer one rings lower.
	 *
	 * Since: 0.47
	 */
	properties[PROP_EXHAUST_LENGTH] = g_param_spec_float ("exhaust-length", NULL, "Metres from the valves to the end of the pipe", 0.3f, 12.0f, 1.0f, rw);
	/**
	 * LrgMachineSoundComponent:silencer:
	 *
	 * How much its silencer takes: 0 is an open pipe, 1 the best there is.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SILENCER] = g_param_spec_float ("silencer", NULL, "How much the silencer takes: 0 an open pipe, 1 the most", 0.0f, 1.0f, 0.6f, rw);
	/**
	 * LrgMachineSoundComponent:shoe-pitch:
	 *
	 * m from shoe to shoe. 0 takes that of the `machine-parts3d` of the machine, so that one
	 * hears the shoes that one sees; without that it is guessed from the length of the tracks.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SHOE_PITCH] = g_param_spec_float ("shoe-pitch", NULL, "From shoe to shoe of a track (m), 0: as in the machine's file", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMachineSoundComponent:seed:
	 *
	 * What is left to chance in its sounds follows from this and from the name of the
	 * machine's entity.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Another number makes another machine of the same kind", 0, G_MAXUINT, 0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_machine_sound_component_init (LrgMachineSoundComponent *self)
{
	self->engine_volume = 1.0f;
	self->hydraulic_volume = 1.0f;
	self->track_volume = 1.0f;
	self->running = TRUE;
	self->cylinders = 6;
	self->idle_rpm = 800.0f;
	self->governed_rpm = 1900.0f;
	self->idle_after = 4.0f;
	self->exhaust_length = 1.0f;
	self->silencer = 0.6f;
	self->searched = SEARCH;
}

LrgMachineSoundComponent *
lrg_machine_sound_component_new (void)
{
	return g_object_new (LRG_TYPE_MACHINE_SOUND_COMPONENT, NULL);
}

gboolean
lrg_machine_sound_component_read (LrgMachineSoundComponent *self,
                                  LrgMachineSoundReading   *out)
{
	g_return_val_if_fail (LRG_IS_MACHINE_SOUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	*out = self->now;
	return self->there;
}

gboolean
lrg_machine_sound_component_read_track (LrgMachineSoundComponent    *self,
                                        guint                        side,
                                        LrgMachineSoundTrackReading *out)
{
	g_return_val_if_fail (LRG_IS_MACHINE_SOUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (!self->there || side >= self->now.n_tracks)
		return FALSE;
	*out = self->track[side];
	return TRUE;
}
