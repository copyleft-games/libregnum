/* lrg-motor-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A motor is in two places: its winding in the wiring, its rotor in the machine.  The
 * machine asks the wiring what there is and tells it what the turning makes.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-sound-component.h"
#include "../air/lrg-air-sound.h"
#include "../electric/lrg-electric-part-private.h"
#include "lrg-machine-private.h"

#define ONE_PASCAL 93.9794f     /* dB */

typedef struct
{
	gfloat         volts;
	gfloat         watts;
	gfloat         rpm;
	gfloat         efficiency;
	gfloat         inertia;
	gfloat         friction;
	gfloat         loudness;
	gchar         *shaft;
	gboolean       regulated;
	gboolean       generates;
	gboolean       turned;      /* by a machine */
	gdouble        makes;       /* V against its supply */
	MachinePlace   place;       /* its id is that of the motor in the train */
	/* sound */
	LrgMotorSound *sound;
	LrgAirSound   *plays_in;
	guint          voice;
} LrgMotorComponentPrivate;

struct _LrgGeneratorComponent
{
	LrgMotorComponent parent_instance;
};

G_DEFINE_TYPE_WITH_PRIVATE (LrgMotorComponent, lrg_motor_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)
G_DEFINE_FINAL_TYPE (LrgGeneratorComponent, lrg_generator_component, LRG_TYPE_MOTOR_COMPONENT)

#define PRIV(self) ((LrgMotorComponentPrivate *) lrg_motor_component_get_instance_private (LRG_MOTOR_COMPONENT (self)))

enum
{
	MOTOR_VOLTS = ELECTRIC_OWN_PROPS,
	MOTOR_WATTS,
	MOTOR_RPM,
	MOTOR_EFFICIENCY,
	MOTOR_INERTIA,
	MOTOR_FRICTION,
	MOTOR_SHAFT,
	MOTOR_LOUDNESS,
	GENERATOR_REGULATED
};

/* ==========================================================================
 * For the machine
 * ========================================================================== */

MachinePlace *
_lrg_motor_component_get_place (LrgMotorComponent *self)
{
	return &PRIV (self)->place;
}

void
_lrg_motor_component_get_plate (LrgMotorComponent *self,
                                MotorPlate        *out)
{
	const LrgMotorComponentPrivate *priv = PRIV (self);
	const gdouble                   watts = (gdouble) priv->watts;
	const gdouble                   volts = (gdouble) priv->volts;
	const gdouble                   speed = (gdouble) priv->rpm * MACHINE_RPM;
	const gdouble                   good = (gdouble) priv->efficiency;

	memset (out, 0, sizeof *out);
	out->inertia = (gdouble) priv->inertia;
	out->friction = (gdouble) priv->friction;
	out->rpm = (gdouble) priv->rpm;
	out->watts = watts;
	out->volts = volts;
	out->regulated = priv->regulated;
	out->shaft = priv->shaft;
	if (priv->generates)
	{
		/* the volts and watts are at its clamps, and what it loses is behind them */
		out->amps = watts / volts;
		out->drive.ohms = (1.0 / good - 1.0) * volts * volts / watts;
		out->drive.volts_by_speed = (volts + out->amps * out->drive.ohms) / speed;
	}
	else
	{
		(void) lrg_drive_motor_init (&out->drive, 0, volts, watts, (gdouble) priv->rpm, good);
		out->amps = watts / (good * volts);
	}
}

/* A rotor that nobody turns would be a short circuit. */
static gdouble
get_ohms (LrgMotorComponent *self)
{
	MotorPlate plate;

	_lrg_motor_component_get_plate (self, &plate);
	return PRIV (self)->turned ? plate.drive.ohms : 1e12;
}

void
_lrg_motor_component_set_turned (LrgMotorComponent *self,
                                 gboolean           turned)
{
	LrgMotorComponentPrivate *priv = PRIV (self);
	LrgElectricPartComponent *part = LRG_ELECTRIC_PART_COMPONENT (self);
	LrgWiring                *wiring = lrg_electric_part_component_get_wiring (part);

	priv->turned = turned;
	if (!turned)
		_lrg_motor_component_set_volts (self, 0.0);
	if (wiring != NULL)
		(void) lrg_wiring_set_ohms (wiring, lrg_electric_part_component_get_id (part), get_ohms (self));
}

void
_lrg_motor_component_set_volts (LrgMotorComponent *self,
                                gdouble            volts)
{
	LrgElectricPartComponent *part = LRG_ELECTRIC_PART_COMPONENT (self);
	LrgWiring                *wiring = lrg_electric_part_component_get_wiring (part);

	/* one that is made anew while it turns has them from the start */
	PRIV (self)->makes = volts;
	if (wiring != NULL)
		(void) lrg_wiring_set_volts (wiring, lrg_electric_part_component_get_id (part), volts);
}

static void
hush (LrgMotorComponentPrivate *priv)
{
	if (priv->voice != 0 && priv->plays_in != NULL)
		lrg_air_sound_stop (priv->plays_in, priv->voice);
	priv->voice = 0;
	g_clear_object (&priv->plays_in);
	g_clear_object (&priv->sound);
}

void
_lrg_motor_component_sound (LrgMotorComponent     *self,
                            const LrgDriveReading *now)
{
	LrgMotorComponentPrivate *priv = PRIV (self);
	LrgWorld3D               *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgAirSoundComponent     *listens = world != NULL ? lrg_air_sound_component_find (world) : NULL;
	LrgAirSound              *system = listens != NULL ? lrg_air_sound_component_get_sound (listens) : NULL;
	LrgWiringReading          mains;
	MotorPlate                plate;
	gfloat                    at[3];

	/* one that stands without current has nothing to say */
	if (system == NULL || entity == NULL || !(priv->loudness > 0.0f) || (fabs (now->speed) < 0.1 && fabs (now->amps) < 1e-3))
	{
		hush (priv);
		return;
	}
	if (priv->plays_in != system)
		hush (priv);
	if (priv->sound == NULL)
	{
		priv->sound = lrg_motor_sound_new (LRG_AIR_PULSE_RATE, priv->place.id);
		priv->plays_in = g_object_ref (system);
	}
	_lrg_motor_component_get_plate (self, &plate);
	(void) lrg_electric_part_component_read (LRG_ELECTRIC_PART_COMPONENT (self), &mains);
	lrg_motor_sound_set (priv->sound, priv->watts, (gfloat) (now->speed / MACHINE_RPM), (gfloat) (now->amps / plate.amps), (gfloat) mains.hertz);
	lrg_entity3d_get_world_position (entity, at);
	if (priv->voice != 0 && lrg_air_sound_is_playing (system, priv->voice))
	{
		lrg_air_sound_move (system, priv->voice, at, NULL);
		lrg_air_sound_set_gain (system, priv->voice, priv->loudness);
		return;
	}
	priv->voice = lrg_air_sound_play_source (system, LRG_AUDIO_SOURCE (priv->sound), ONE_PASCAL, at);
	if (priv->voice != 0)
		lrg_air_sound_set_gain (system, priv->voice, priv->loudness);
}

gboolean
lrg_motor_component_read_drive (LrgMotorComponent *self,
                                LrgDriveReading   *reading)
{
	const LrgMotorComponentPrivate *priv;

	g_return_val_if_fail (LRG_IS_MOTOR_COMPONENT (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	priv = PRIV (self);
	memset (reading, 0, sizeof *reading);
	return priv->place.train != NULL && priv->place.id != 0 && lrg_drive_train_read (priv->place.train, priv->place.id, reading);
}

/* ==========================================================================
 * For the wiring
 * ========================================================================== */

static void
lrg_motor_component_describe (LrgElectricPartComponent *part,
                              LrgWiringPart            *out)
{
	LrgMotorComponent *self = LRG_MOTOR_COMPONENT (part);

	out->volts = PRIV (self)->makes;
	out->ohms = get_ohms (self);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static gfloat *
motor_float (LrgMotorComponentPrivate *priv,
             guint                     prop_id)
{
	switch (prop_id)
	{
	case MOTOR_VOLTS: return &priv->volts;
	case MOTOR_WATTS: return &priv->watts;
	case MOTOR_RPM: return &priv->rpm;
	case MOTOR_EFFICIENCY: return &priv->efficiency;
	case MOTOR_INERTIA: return &priv->inertia;
	case MOTOR_FRICTION: return &priv->friction;
	case MOTOR_LOUDNESS: return &priv->loudness;
	default: return NULL;
	}
}

static void
lrg_motor_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgMotorComponentPrivate *priv = PRIV (object);
	const gfloat             *number = motor_float (priv, prop_id);

	if (number != NULL)
		g_value_set_float (value, *number);
	else if (prop_id == MOTOR_SHAFT)
		g_value_set_string (value, priv->shaft);
	else if (prop_id == GENERATOR_REGULATED)
		g_value_set_boolean (value, priv->regulated);
	else
		_lrg_electric_part_get_property (object, prop_id, value, pspec);
}

static void
lrg_motor_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgMotorComponentPrivate *priv = PRIV (object);
	gfloat                   *number = motor_float (priv, prop_id);

	if (number != NULL)
	{
		if (!isfinite (g_value_get_float (value)))
			return;
		*number = g_value_get_float (value);
		if (prop_id == MOTOR_VOLTS || prop_id == MOTOR_WATTS || prop_id == MOTOR_EFFICIENCY)
			_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (object));
	}
	else if (prop_id == MOTOR_SHAFT)
	{
		(void) g_set_str (&priv->shaft, g_value_get_string (value));
		priv->place.placed = FALSE;
	}
	else if (prop_id == GENERATOR_REGULATED)
		priv->regulated = g_value_get_boolean (value);
	else
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
}

static void
lrg_motor_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	hush (PRIV (component));
	_lrg_machine_part_leave (component);
	LRG_COMPONENT_CLASS (lrg_motor_component_parent_class)->world_exited (component, world);
}

static void
lrg_motor_component_dispose (GObject *object)
{
	LrgMotorComponentPrivate *priv = PRIV (object);

	hush (priv);
	_lrg_machine_place_clear (&priv->place);
	g_clear_pointer (&priv->shaft, g_free);
	G_OBJECT_CLASS (lrg_motor_component_parent_class)->dispose (object);
}

static void
install_plate (GObjectClass *object_class,
               gfloat        watts,
               gfloat        rpm,
               gfloat        efficiency,
               gfloat        inertia)
{
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	/**
	 * LrgMotorComponent:volts:
	 *
	 * V on its plate.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_VOLTS, g_param_spec_float ("volts", NULL, "V on its plate", 1e-3f, 1e6f, 230.0f, flags));
	/**
	 * LrgMotorComponent:watts:
	 *
	 * W on its plate: what it gives, at the shaft or, when it is a generator, at its
	 * clamps.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_WATTS, g_param_spec_float ("watts", NULL, "W on its plate: what it gives", 1e-3f, 1e9f, watts, flags));
	/**
	 * LrgMotorComponent:rpm:
	 *
	 * Turns a minute on its plate, at full load.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_RPM, g_param_spec_float ("rpm", NULL, "Turns a minute on its plate", 1.0f, 1e6f, rpm, flags));
	/**
	 * LrgMotorComponent:efficiency:
	 *
	 * How much of what goes in comes out at full load. What it loses it loses in its
	 * winding, so this says as well how much current it takes to start.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_EFFICIENCY,
	                                 g_param_spec_float ("efficiency", NULL, "How much of what goes in comes out", 0.05f, 0.995f, efficiency, flags));
	/**
	 * LrgMotorComponent:inertia:
	 *
	 * kg m2 of its rotor, which comes on top of that of the shaft it is on.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_INERTIA, g_param_spec_float ("inertia", NULL, "kg m2 of its rotor", 1e-9f, 1e9f, inertia, flags));
	/**
	 * LrgMotorComponent:friction:
	 *
	 * N m of its own bearings and brushes.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_FRICTION, g_param_spec_float ("friction", NULL, "N m of its bearings", 0.0f, 1e9f, 0.0f, flags));
	/**
	 * LrgMotorComponent:shaft:
	 *
	 * Path, name or GUID of the entity whose shaft it turns; empty: its own.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_SHAFT, g_param_spec_string ("shaft", NULL, "Entity whose shaft it turns, empty: its own", NULL, flags));
	/**
	 * LrgMotorComponent:loudness:
	 *
	 * By which its sound is multiplied, 0 for none. It is heard where the level has an
	 * #LrgAirSoundComponent.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, MOTOR_LOUDNESS, g_param_spec_float ("loudness", NULL, "Of its sound, 0: none", 0.0f, 10.0f, 1.0f, flags));
}

static void
lrg_motor_component_class_init (LrgMotorComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_MOTOR, ELECTRIC_CLOSED | ELECTRIC_CONTROL);
	object_class->get_property = lrg_motor_component_get_property;
	object_class->set_property = lrg_motor_component_set_property;
	object_class->dispose = lrg_motor_component_dispose;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_motor_component_world_exited;
	LRG_ELECTRIC_PART_COMPONENT_CLASS (klass)->describe = lrg_motor_component_describe;
	install_plate (object_class, 1500.0f, 2900.0f, 0.85f, 0.005f);
}

static void
lrg_motor_component_init (LrgMotorComponent *self)
{
	LrgMotorComponentPrivate *priv = PRIV (self);

	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_MOTOR);
	priv->volts = 230.0f;
	priv->watts = 1500.0f;
	priv->rpm = 2900.0f;
	priv->efficiency = 0.85f;
	priv->inertia = 0.005f;
	priv->loudness = 1.0f;
}

LrgMotorComponent *
lrg_motor_component_new (void)
{
	return g_object_new (LRG_TYPE_MOTOR_COMPONENT, NULL);
}

static void
lrg_generator_component_class_init (LrgGeneratorComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_SOURCE, ELECTRIC_CLOSED | ELECTRIC_CONTROL | ELECTRIC_HERTZ | ELECTRIC_EARTHED);
	object_class->get_property = lrg_motor_component_get_property;
	object_class->set_property = lrg_motor_component_set_property;
	install_plate (object_class, 5000.0f, 1500.0f, 0.88f, 0.05f);
	/**
	 * LrgGeneratorComponent:regulated:
	 *
	 * Whether it keeps its volts at any speed near that on its plate and with any
	 * load. Else they go with the speed.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, GENERATOR_REGULATED,
	                                 g_param_spec_boolean ("regulated", NULL, "Keeps its volts at any speed and load", TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_generator_component_init (LrgGeneratorComponent *self)
{
	LrgMotorComponentPrivate *priv = PRIV (self);
	LrgWiringPart            *is = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));

	/* it began as a motor, and only a source has a neutral that is earthed */
	is->kind = LRG_WIRING_KIND_SOURCE;
	is->hertz = 50.0;
	is->earthed = TRUE;
	priv->generates = priv->regulated = TRUE;
	priv->watts = 5000.0f;
	priv->rpm = 1500.0f;
	priv->efficiency = 0.88f;
	priv->inertia = 0.05f;
}

LrgGeneratorComponent *
lrg_generator_component_new (void)
{
	return g_object_new (LRG_TYPE_GENERATOR_COMPONENT, NULL);
}
