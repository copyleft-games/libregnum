/* lrg-motor-vehicle-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It takes part in the physics of the level after the bodies: before a step it sees to it
 * that its body is there and is on wheels, after it it remembers where the wheels are,
 * beside the body, and for each picture it puts their entities between the last two
 * places, as the body is.  Where wheels are drawn never comes back into the simulation.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-body-state-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../ground/lrg-ground-component.h"
#include "../life/lrg-life-component.h"
#include "lrg-car-crumple-private.h"
#include "lrg-car-doors-private.h"
#include "lrg-car-occupants-private.h"
#include "lrg-crumple-look-private.h"
#include "../person/lrg-person-component.h"
#include "../substance/lrg-wound-component.h"
#include "lrg-car-system-private.h"
#include "lrg-drive-private.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-chain-look-private.h"
#include "lrg-restraint-look-private.h"
#include "lrg-tow-gear-private.h"
#include "lrg-tire-look-private.h"
#include "lrg-tire-air.h"
#include "lrg-vehicle-setup-private.h"
#include "lrg-crumple-private.h"
#include "lrg-vehicle-net-private.h"
#include "../world3d/components/lrg-rigid-body-component-private.h"

#define STATE_VERSION 1
/* and with what is switched on and the systems of a car */
#define STATE_VERSION_CAR 2
/* and with a byte that says what more there is: bits of SAVED_ */
#define STATE_VERSION_MORE 3
#define SAVED_DOORS  (1u << 0)  /* a door that is open */
#define SAVED_PEOPLE (1u << 1)  /* who is in it, when that is not the driver with the belt on */
#define SAVED_SETUP  (1u << 2)  /* what is set otherwise on it than its file says */
/* steps from one look at the weather to the next */
#define AIRING 15
#define WHEELS        (LRG_MOTOR_VEHICLE_AXLES * 2)
/* turns of a steering wheel by those of the front wheels, as in common cars */
#define STEERING_RATIO 15.0
/* m, how far a pedal goes; a guess */
#define PEDAL_TRAVEL 0.05
/* how much of the view cracks all over a windscreen take; a guess */
#define HIDES 0.6

/* where a wheel is, beside the body */
typedef struct
{
	gfloat  at[3];
	gfloat  turn[4];
	gdouble rolled;
	gfloat  normal[3];      /* of the ground, in the world */
	gfloat  gives;          /* m that the tire is pressed in */
} Place;

typedef struct
{
	LrgEntity3D *hub;           /* weak */
	LrgEntity3D *wheel;         /* weak */
	LrgEntity3D *tire;          /* weak */
	LrgTireLook *flat;
	LrgChainLook *chains;       /* once they were drawn */
	gfloat       twin;          /* m between two tires on its side, 0 for one */
	Place        before;
	Place        now;
} Look;

/* for a car that somebody else simulates */
typedef struct
{
	LrgVehicleShown shown;
	gboolean        any;            /* something was shown yet */
	gboolean        there;          /* and its body has been put there */
	guint           body;           /* this one has the mass of the car */
} Guide;

struct _LrgMotorVehicleComponent
{
	LrgComponent        parent_instance;

	gchar              *path;
	gchar              *aids;
	LrgVehiclePreset    preset;
	gboolean             sinks;       /* into ground that gives */
	gboolean            running;
	gboolean            tires_give;  /* also to look at */
	gboolean            feels;       /* what others do to it, within its small steps */
	guint               pulls;       /* how many things hang on it that want that */
	LrgMotorControls    controls;
	LrgGearboxMode      mode;
	LrgCarSwitches      switches;
	LrgCarSwitches      felt;        /* what the systems are told: a broken window is an open one */
	LrgCarDoors         doors;
	guint               people;      /* bits by LrgOccupantSeat */
	guint               unbelted;
	gboolean            injuries;
	guint               luck;
	LrgConditions       air;         /* where no life3d says it */

	gchar              *setup_path;
	LrgSnowChains       chains;
	LrgVehicleSetup    *setup;       /* a copy, NULL without one */
	LrgMotorVehicleDef *plain;       /* as its file has it */
	LrgMotorVehicleDef *def;         /* and with the setup */
	LrgMotorVehicle    *vehicle;
	gboolean            tried;       /* its file, and it cannot be read */
	gboolean            begun;       /* it has been on wheels */
	guint               refused;     /* a body that cannot have any */
	guint               asked;       /* generation of the switches */
	gboolean            asked_once;

	LrgWorld3D         *home;        /* while in it */
	Look                looks[WHEELS];
	LrgEntity3D        *column;      /* weak: the steering wheel */
	gfloat              column_rest[4];
	gfloat              wheel_angle; /* it is drawn at this, in degrees */
	LrgEntity3D        *pedals[3];   /* weak: throttle, brake, clutch */
	gfloat              pedal_rest[3][3];
	gdouble             steer[2];    /* of the front, before and now */
	LrgCrumpleLook     *dents;       /* once it has a frame that yields */
	LrgRestraintLook   *restraints;  /* belts and airbags, once they were drawn */
	LrgPersonComponent *sitters[LRG_OCCUPANT_SEAT_LAST];   /* weak */
	LrgOccupantReading  sat[LRG_OCCUPANT_SEAT_LAST];       /* a step ago */
	gboolean            has_sat[LRG_OCCUPANT_SEAT_LAST];
	LrgOccupantRisks    risked[LRG_OCCUPANT_SEAT_LAST];    /* with "injuries": before this step */
	gfloat              between;     /* 0: that is drawn .. 1: now */
	gboolean            looked;      /* for its entities */
	gboolean            placed;

	/* the systems of a car; with none on, nothing below is used */
	LrgCarSystems      *systems;
	LrgCarReading       reading;
	LrgConditions       outside;
	guint               aired;       /* steps until it is looked at again */
	gdouble             blinking;    /* s that indicators are on, while nothing works them out */

	Guide              *guide;       /* NULL: it is simulated here */

	gchar              *save_id;
	GBytes             *saved;       /* waits for the body to be there */
};

struct _LrgDriveSurfaceComponent
{
	LrgComponent parent_instance;
	gfloat       friction;
	gfloat       slide_friction;
	gfloat       firm;
	gfloat       wetness;
	gfloat       water;
};

static void lrg_motor_vehicle_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_motor_vehicle_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMotorVehicleComponent, lrg_motor_vehicle_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_motor_vehicle_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_motor_vehicle_component_stateful_init))
G_DEFINE_FINAL_TYPE (LrgDriveSurfaceComponent, lrg_drive_surface_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_VEHICLE_PATH,
	PROP_SYSTEMS,
	PROP_AIDS,
	PROP_PEOPLE,
	PROP_UNBELTED,
	PROP_INJURIES,
	PROP_LUCK,
	PROP_RUNNING,
	PROP_MODE,
	PROP_THROTTLE,
	PROP_BRAKE,
	PROP_CLUTCH,
	PROP_STEER,
	PROP_HAND_BRAKE,
	PROP_IGNITION,
	PROP_STARTER,
	PROP_LIGHTS,
	PROP_INDICATOR,
	PROP_HAZARD,
	PROP_HORN,
	PROP_WIPERS,
	PROP_WASHER,
	PROP_BLOWER,
	PROP_WARMTH,
	PROP_SCREEN,
	PROP_RECIRCULATE,
	PROP_COOLER,
	PROP_REAR_HEATER,
	PROP_WINDOW_FL,
	PROP_WINDOW_FR,
	PROP_WINDOW_RL,
	PROP_WINDOW_RR,
	PROP_AIR_TEMPERATURE,
	PROP_AIR_HUMIDITY,
	PROP_RAIN,
	PROP_SPEED,
	PROP_RPM,
	PROP_GEAR,
	PROP_FUEL,
	PROP_CHARGE,
	PROP_WHEEL_ANGLE,
	PROP_TIRES_GIVE,
	PROP_FEELS_OTHERS,
	PROP_SETUP_PATH,
	PROP_CHAINS,
	N_PROPS
};

enum
{
	SURFACE_PROP_0,
	SURFACE_PROP_FRICTION,
	SURFACE_PROP_SLIDE_FRICTION,
	SURFACE_PROP_FIRM,
	SURFACE_PROP_WETNESS,
	SURFACE_PROP_WATER,
	N_SURFACE_PROPS
};

enum
{
	SIGNAL_BROKE,
	SIGNAL_INJURED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];
static GParamSpec *properties[N_PROPS];
static GParamSpec *surface_properties[N_SURFACE_PROPS];

static gboolean get_body (LrgMotorVehicleComponent *self, LrgBodyState *out);

/* =================================================================== * The ground
 * ========================================================================== */

void
_lrg_drive_feel_surface (LrgWorld3D      *home,
                         const LrgRayHit *hit,
                         gboolean         sinks,
                         LrgMotorGround  *ground)
{
	LrgEntity3D *entity = home != NULL ? lrg_world3d_find_body_entity (home, hit->body) : NULL;

	if (entity != NULL && sinks)
	{
		LrgComponent *gives = lrg_entity3d_get_component (entity, LRG_TYPE_GROUND_COMPONENT);

		if (gives != NULL)
			ground->soil = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (gives));
	}
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *is = lrg_entity3d_get_component (entity, LRG_TYPE_DRIVE_SURFACE_COMPONENT);

		if (is == NULL || !lrg_component_get_enabled (is))
			continue;
		ground->friction = (gdouble) LRG_DRIVE_SURFACE_COMPONENT (is)->friction;
		ground->slide_friction = (gdouble) LRG_DRIVE_SURFACE_COMPONENT (is)->slide_friction;
		ground->wetness = (gdouble) LRG_DRIVE_SURFACE_COMPONENT (is)->wetness;
		ground->firm = (gdouble) LRG_DRIVE_SURFACE_COMPONENT (is)->firm;
		ground->water = (gdouble) LRG_DRIVE_SURFACE_COMPONENT (is)->water;
		return;
	}
}

static void
feel_surface (LrgMotorVehicle *vehicle,
              const LrgRayHit *hit,
              LrgMotorGround  *ground,
              gpointer         user_data)
{
	LrgMotorVehicleComponent *self = user_data;

	(void) vehicle;
	_lrg_drive_feel_surface (self->home, hit, self->sinks, ground);
}

/* =================================================================== * The vehicle
 * ========================================================================== */

static void
let_go (LrgMotorVehicleComponent *self)
{
	if (self->vehicle != NULL)
		lrg_motor_vehicle_detach (self->vehicle);
	self->refused = LRG_PHYSICS_NO_BODY;
	self->placed = FALSE;
	memset (self->has_sat, 0, sizeof self->has_sat);
}

/* "hatchback" is one of the vehicles that come with the engine or the game */
static gchar *
find_file (const gchar *path,
           const gchar *folder,
           const gchar *kind)
{
	g_autoptr(GPtrArray) folders = NULL;
	g_autofree gchar    *name = NULL;
	guint                i;

	if (strpbrk (path, "./\\") != NULL)
		return g_strdup (path);
	folders = _lrg_data_folders ("LRG_VEHICLE_PATH", "vehicles");
	name = g_strconcat (path, kind, NULL);
	for (i = 0; i < folders->len; i++)
	{
		g_autofree gchar *file = g_build_filename (g_ptr_array_index (folders, i), folder, name, NULL);

		if (g_file_test (file, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&file);
	}
	return g_strdup (name);
}

/* The aids of the file, or those that the level names. */
static void
give_aids (LrgMotorVehicleComponent *self)
{
	LrgDriveAidsSpec  aids;
	g_auto(GStrv)     names = NULL;
	g_autoptr(GError) error = NULL;
	guint             i;

	if (self->vehicle == NULL)
		return;
	lrg_motor_vehicle_def_get_aids (self->def, &aids);
	if (self->aids != NULL && *self->aids != '\0')
	{
		const gdouble help = aids.steer_help;

		aids.anti_lock = aids.traction = aids.stability = aids.launch = FALSE;
		aids.steer_help = 0.0;
		names = g_strsplit_set (self->aids, ", ", -1);
		for (i = 0; names[i] != NULL; i++)
		{
			const gchar   *name = names[i];
			const gboolean all = g_str_equal (name, "all");

			aids.anti_lock |= all || g_str_equal (name, "anti-lock");
			aids.traction |= all || g_str_equal (name, "traction");
			aids.stability |= all || g_str_equal (name, "stability");
			aids.launch |= all || g_str_equal (name, "launch");
			if (all || g_str_equal (name, "steer-help"))
				aids.steer_help = help > 0.0 ? help : 1.0;
			else if (*name != '\0' && !g_str_equal (name, "none") && !g_str_equal (name, "anti-lock") && !g_str_equal (name, "traction") &&
			         !g_str_equal (name, "stability") && !g_str_equal (name, "launch"))
				g_warning ("motor-vehicle3d: there is no aid '%s'", name);
		}
	}
	if (!lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (self->vehicle), &aids, &error))
		g_warning ("motor-vehicle3d: %s", error->message);
}

static GObject *
get_frame (LrgMotorVehicleComponent *self)
{
	return self->systems != NULL ? _lrg_car_systems_get (self->systems, LRG_VEHICLE_SYSTEM_CRUMPLE) : NULL;
}

GObject *
_lrg_motor_vehicle_component_get_frame (LrgMotorVehicleComponent *self)
{
	return get_frame (self);
}

/* Where the wind blows in: windows, and also doors that are open and panes that are gone. */
static void
feel_openings (LrgMotorVehicleComponent *self)
{
	/* in the order of the windows */
	static const gchar *const panes[LRG_CAR_WINDOWS] = { "body/window-left", "body/window-right", "body/window-left", "body/window-right" };
	GObject *frame = get_frame (self);
	guint    i;

	self->felt = self->switches;
	for (i = 0; i < LRG_CAR_WINDOWS; i++)
	{
		self->felt.windows[i] = MAX (self->felt.windows[i], self->doors.is[LRG_CAR_DOOR_LEFT + i]);
		if (frame != NULL && _lrg_car_crumple_is_broken (frame) &&
		    (_lrg_car_crumple_get_broken (frame, panes[i]) >= 0.5 || (i > 1 && _lrg_car_crumple_get_broken (frame, "body/rear-window") >= 0.5)))
			self->felt.windows[i] = 1.0;
	}
}

/* "driver, passenger" and back. */
static const gchar *const seat_words[] = { "driver", "passenger" };

static guint
read_seats (const gchar *text)
{
	g_auto(GStrv) words = g_strsplit_set (text != NULL ? text : "", ", ", -1);
	guint         bits = 0, i, k;

	for (i = 0; words[i] != NULL; i++)
	{
		for (k = 0; k < G_N_ELEMENTS (seat_words) && !g_str_equal (words[i], seat_words[k]); k++)
			;
		if (k < G_N_ELEMENTS (seat_words))
			bits |= 1u << k;
		else if (*words[i] != '\0' && !g_str_equal (words[i], "none"))
			g_warning ("motor-vehicle3d: there is no seat '%s'", words[i]);
	}
	return bits;
}

static gchar *
write_seats (guint bits)
{
	return g_strconcat ((bits & 1u) != 0 ? seat_words[0] : (bits == 0 ? "none" : ""), bits == 3u ? ", " : "", (bits & 2u) != 0 ? seat_words[1] : "", NULL);
}

/* What the systems of the car see and change. */
static void
lay_out_case (LrgMotorVehicleComponent  *self,
              LrgCarCase                *of,
              LrgMotorVehicleSpec       *spec,
              LrgMotorControls          *controls,
              LrgCarReading             *reading)
{
	memset (of, 0, sizeof *of);
	lrg_motor_vehicle_get_spec (self->vehicle, spec);
	*controls = self->controls;
	of->component = LRG_COMPONENT (self);
	of->world = self->home;
	of->entity = lrg_component_get_entity (LRG_COMPONENT (self));
	of->vehicle = self->vehicle;
	of->def = self->def;
	of->spec = spec;
	feel_openings (self);
	of->switches = &self->felt;
	of->controls = controls;
	of->reading = reading;
	of->outside = self->outside;
	of->pressure = 101325.0;
	of->people = self->people;
	of->unbelted = self->unbelted;
}

/* The weather where it is, now and then: it changes slowly, and a look costs. */
static void
feel_air (LrgMotorVehicleComponent *self)
{
	LrgLifeComponent *life;
	LrgOutdoors      *outdoors;
	LrgBodyState      body;

	if (self->aired > 0)
	{
		self->aired--;
		return;
	}
	self->aired = AIRING - 1;
	self->outside = self->air;
	life = self->home != NULL ? lrg_life_component_find (self->home) : NULL;
	outdoors = life != NULL && lrg_life_component_get_life (life) != NULL ? lrg_life_get_outdoors (lrg_life_component_get_life (life)) : NULL;
	if (outdoors != NULL && get_body (self, &body))
	{
		/* above its roof, which is no shelter from the rain that falls on it */
		const gdouble at[3] = { (gdouble) body.numbers[0], (gdouble) body.numbers[1] + 2.5, (gdouble) body.numbers[2] };

		lrg_outdoors_sample (outdoors, at, 1.0, &self->outside);
	}
}

/* Makes the systems that are switched on, and drops the others. */
static void
choose_systems (LrgMotorVehicleComponent *self)
{
	GObject                               *thing = (GObject *) lrg_component_get_entity (LRG_COMPONENT (self));
	const LrgCarSystemClass *const        *rows;
	g_autofree guint                      *parts = NULL;
	LrgCarCase                             of;
	LrgMotorVehicleSpec                    spec;
	LrgMotorControls                       controls;
	gboolean                               any = FALSE;
	guint                                  n, i, k;

	rows = _lrg_car_system_list (&n);
	parts = g_new0 (guint, n + 1);
	for (i = 0; i < n; i++)
	{
		for (k = 0; k < LRG_CAR_SYSTEM_NAMES && rows[i]->names[k] != NULL; k++)
			if (lrg_vehicle_system_is_on (thing, self->preset, rows[i]->names[k]))
				parts[i] |= 1u << k;
		any |= parts[i] != 0;
	}
	if (self->systems == NULL && !any)
		return;
	if (self->systems == NULL)
	{
		self->systems = _lrg_car_systems_new ();
		/* asking again must not count as a step */
		self->aired = 0;
		feel_air (self);
	}
	lay_out_case (self, &of, &spec, &controls, &self->reading);
	_lrg_car_begin_reading (&of);
	_lrg_car_systems_choose (self->systems, &of, parts);
	if (!any)
		g_clear_pointer (&self->systems, _lrg_car_systems_free);
}

/* What is simulated: asked again when anybody has said something else. */
static void
ask_switches (LrgMotorVehicleComponent *self)
{
	GObject             *thing = (GObject *) lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMotorVehicleSpec  spec;
	gboolean             fuel, wears, warms;
	guint                i;

	if (self->vehicle == NULL || (self->asked_once && self->asked == lrg_substance_parts_get_generation ()))
		return;
	fuel = lrg_vehicle_system_is_on (thing, self->preset, LRG_VEHICLE_SYSTEM_FUEL);
	wears = lrg_vehicle_system_is_on (thing, self->preset, LRG_VEHICLE_SYSTEM_TIRE_WEAR);
	warms = lrg_vehicle_system_is_on (thing, self->preset, LRG_VEHICLE_SYSTEM_TIRE_HEAT);
	self->sinks = lrg_vehicle_system_is_on (thing, self->preset, LRG_VEHICLE_SYSTEM_GROUND);
	lrg_motor_vehicle_set_uses_fuel (self->vehicle, fuel);
	lrg_motor_vehicle_get_spec (self->vehicle, &spec);
	for (i = 0; i < spec.n_axles * 2; i++)
	{
		LrgTire *tire = lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2);

		lrg_tire_set_wears (tire, wears);
		lrg_tire_set_warms (tire, warms);
	}
	choose_systems (self);
	/* asking makes switches known, which counts as saying something */
	self->asked = lrg_substance_parts_get_generation ();
	self->asked_once = TRUE;
}

/* What "setup-path" says, and the vehicle with that. */
static LrgMotorVehicleDef *
load_setup (LrgMotorVehicleComponent  *self,
            LrgVehicleSetup          **setup,
            GError                   **error)
{
	g_autofree gchar           *file = find_file (self->setup_path, self->path != NULL ? self->path : "", ".setup.yaml");
	g_autoptr(LrgVehicleSetup)  read = lrg_vehicle_setup_new_from_file (self->plain, file, error);
	LrgMotorVehicleDef         *tuned = read != NULL ? lrg_vehicle_setup_apply (read, error) : NULL;

	if (tuned != NULL)
		*setup = g_steal_pointer (&read);
	return tuned;
}

GType
lrg_snow_chains_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SNOW_CHAINS_NONE, "LRG_SNOW_CHAINS_NONE", "none" },
			{ LRG_SNOW_CHAINS_DRIVEN, "LRG_SNOW_CHAINS_DRIVEN", "driven" },
			{ LRG_SNOW_CHAINS_ALL, "LRG_SNOW_CHAINS_ALL", "all" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSnowChains", values));
	}
	return (GType) type;
}

static void
give_chains (LrgMotorVehicleComponent *self)
{
	LrgMotorVehicleSpec spec;
	guint               i;

	if (self->vehicle == NULL)
		return;
	lrg_motor_vehicle_get_spec (self->vehicle, &spec);
	for (i = 0; i < spec.n_axles * 2; i++)
	{
		LrgTire *tire = lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2);

		if (tire != NULL)
			lrg_tire_set_chains (tire, self->chains == LRG_SNOW_CHAINS_ALL || (self->chains == LRG_SNOW_CHAINS_DRIVEN && spec.axles[i / 2].driven));
	}
}

static gboolean
ensure_vehicle (LrgMotorVehicleComponent *self)
{
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleSpec spec;

	if (self->vehicle != NULL)
		return TRUE;
	if (self->def == NULL && self->path != NULL && *self->path != '\0' && !self->tried)
	{
		g_autofree gchar *file = find_file (self->path, self->path, ".vehicle.yaml");

		self->tried = TRUE;
		self->def = lrg_motor_vehicle_def_new_from_file (file, &error);
		if (self->def == NULL)
			g_warning ("motor-vehicle3d: %s", error->message);
	}
	if (self->def == NULL)
		return FALSE;
	if (self->plain == NULL)
		self->plain = g_object_ref (self->def);
	if (self->setup == NULL && self->setup_path != NULL && *self->setup_path != '\0')
	{
		LrgMotorVehicleDef *tuned = load_setup (self, &self->setup, &error);

		if (tuned == NULL)
			g_warning ("motor-vehicle3d: %s", error->message);
		else
		{
			g_object_unref (self->def);
			self->def = tuned;
		}
		g_clear_error (&error);
	}
	lrg_motor_vehicle_def_get_spec (self->def, &spec);
	self->vehicle = lrg_motor_vehicle_new (&spec, &error);
	if (self->vehicle == NULL)
	{
		/* a file that was read has been checked, so this does not happen */
		g_warning ("motor-vehicle3d: %s", error->message);
		g_clear_object (&self->def);
		g_clear_object (&self->plain);
		g_clear_object (&self->setup);
		return FALSE;
	}
	self->begun = FALSE;
	self->asked_once = FALSE;
	lrg_motor_vehicle_set_ground_func (self->vehicle, feel_surface, self, NULL);
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (self->vehicle), self->mode);
	give_aids (self);
	give_chains (self);
	lrg_motor_vehicle_set_feels_others (self->vehicle, self->feels || self->pulls > 0);
	return TRUE;
}

void
_lrg_motor_vehicle_component_feel (LrgMotorVehicleComponent *self,
                                   gboolean                  begins)
{
	if (begins)
		self->pulls++;
	else if (self->pulls > 0)
		self->pulls--;
	if (self->vehicle != NULL)
		lrg_motor_vehicle_set_feels_others (self->vehicle, self->feels || self->pulls > 0);
}

static void
forget_vehicle (LrgMotorVehicleComponent *self)
{
	let_go (self);
	g_clear_pointer (&self->systems, _lrg_car_systems_free);
	g_clear_object (&self->vehicle);
	g_clear_object (&self->def);
	g_clear_object (&self->plain);
	g_clear_object (&self->setup);
	self->tried = FALSE;
}

/* The systems of a car as they are, made anew for what its def says now. */
static gboolean
renew_systems (LrgMotorVehicleComponent  *self,
               GError                   **error)
{
	g_autoptr(LrgStateBuffer) held = lrg_state_buffer_new ();
	const LrgConditions       outside = self->outside;
	const guint               aired = self->aired;
	LrgCarCase                of;
	LrgMotorVehicleSpec       spec;
	LrgMotorControls          controls;

	self->asked_once = FALSE;
	if (self->systems == NULL)
	{
		ask_switches (self);
		return TRUE;
	}
	_lrg_car_systems_save (self->systems, held);
	g_clear_pointer (&self->systems, _lrg_car_systems_free);
	ask_switches (self);
	self->outside = outside;
	self->aired = aired;
	if (self->systems == NULL)
		return TRUE;
	lay_out_case (self, &of, &spec, &controls, &self->reading);
	return _lrg_car_systems_load (self->systems, &of, held, error);
}

/* Tires that somebody has filled otherwise.  Air that the systems keep would put back what
 * was in them. */
static void
fill_tires (LrgMotorVehicleComponent  *self,
            const LrgMotorVehicleSpec *was,
            const LrgMotorVehicleSpec *is)
{
	GObject *air = lrg_motor_vehicle_component_get_system (self, "tire-air");
	guint    i, k;

	for (i = 0; air != NULL && i < is->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &is->axles[i];
		const gdouble           now = axle->pressure > 0.0 ? axle->pressure : axle->tire.nominal_pressure;

		for (k = 0; k < 2 && axle->pressure != was->axles[i].pressure; k++)
			(void) lrg_tire_air_fill (LRG_TIRE_AIR (air), i, k, now);
	}
}

/* Puts @setup in, or takes the one there is out.  A car that drives goes on: another vehicle
 * is made, takes over all that the old one did, and gets its body. */
static gboolean
put_setup (LrgMotorVehicleComponent  *self,
           LrgVehicleSetup           *setup,
           GError                   **error)
{
	g_autoptr(LrgMotorVehicleDef) next = NULL, def = NULL;
	g_autoptr(LrgMotorVehicle)    vehicle = NULL, had = NULL;
	g_autoptr(LrgStateBuffer)     goes = lrg_state_buffer_new ();
	g_autoptr(LrgDynamicsWorld)   physics = NULL;
	LrgDynamicsWorld             *world = NULL;
	LrgMotorVehicleSpec           was, is;
	guint                         body;
	gboolean                      good;

	next = setup != NULL ? lrg_vehicle_setup_apply (setup, error) : g_object_ref (self->plain);
	if (next == NULL)
		return FALSE;
	lrg_motor_vehicle_def_get_spec (next, &is);
	vehicle = lrg_motor_vehicle_new (&is, error);
	if (vehicle == NULL)
		return FALSE;
	lrg_motor_vehicle_get_spec (self->vehicle, &was);
	body = lrg_motor_vehicle_get_body (self->vehicle, &world);
	if (world != NULL)
		physics = g_object_ref (world);

	had = g_steal_pointer (&self->vehicle);
	def = g_steal_pointer (&self->def);
	self->vehicle = g_steal_pointer (&vehicle);
	self->def = g_steal_pointer (&next);
	lrg_motor_vehicle_set_ground_func (self->vehicle, feel_surface, self, NULL);
	give_aids (self);
	good = _lrg_motor_vehicle_take_over (self->vehicle, had, error);
	if (good && physics != NULL)
	{
		/* to get a body is to begin anew, so what it does is put back */
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->vehicle), goes);
		lrg_motor_vehicle_detach (had);
		good = lrg_motor_vehicle_attach (self->vehicle, physics, body, error) &&
		       lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->vehicle), goes, error);
	}
	if (good && renew_systems (self, error))
	{
		fill_tires (self, &was, &is);
		if (setup != NULL)
			g_object_ref (setup);
		g_clear_object (&self->setup);
		self->setup = setup;
		return TRUE;
	}
	/* as it was */
	g_set_object (&self->vehicle, had);
	g_set_object (&self->def, def);
	if (physics != NULL && lrg_motor_vehicle_get_body (had, NULL) != body)
	{
		g_autoptr(LrgStateBuffer) old = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (had), old);
		(void) lrg_motor_vehicle_attach (had, physics, body, NULL);
		(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (had), old, NULL);
	}
	(void) renew_systems (self, NULL);
	return FALSE;
}

/* Another "setup-path" for a vehicle that is there. */
static void
read_setup (LrgMotorVehicleComponent *self)
{
	g_autoptr(LrgVehicleSetup)    setup = NULL;
	g_autoptr(LrgMotorVehicleDef) tuned = NULL;
	g_autoptr(GError)             error = NULL;

	if (self->setup_path != NULL && *self->setup_path != '\0')
		tuned = load_setup (self, &setup, &error);
	if (error == NULL)
		(void) put_setup (self, setup, &error);
	if (error != NULL)
		g_warning ("motor-vehicle3d: %s", error->message);
}

/* =================================================================== * Its entities
 * ========================================================================== */

static LrgEntity3D *
find_part (LrgEntity3D *entity,
           const gchar *what,
           guint        axle,
           guint        n_axles,
           guint        side)
{
	const gchar      *word = side == 0 ? "left" : "right";
	const gchar      *row = axle == 0 ? "front" : axle == n_axles - 1 ? "rear" : NULL;
	g_autofree gchar *numbered = g_strdup_printf ("%s-%u-%s", what, axle + 1, word);
	g_autofree gchar *named = row != NULL ? g_strdup_printf ("%s-%s-%s", what, row, word) : NULL;
	LrgEntity3D      *found = lrg_entity3d_find_child (entity, numbered, TRUE);

	return found != NULL || named == NULL ? found : lrg_entity3d_find_child (entity, named, TRUE);
}

static void
drop_looks (LrgMotorVehicleComponent *self)
{
	guint i;

	g_clear_pointer (&self->dents, _lrg_crumple_look_free);
	g_clear_pointer (&self->restraints, _lrg_restraint_look_free);
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
		g_clear_weak_pointer (&self->sitters[i]);
	for (i = 0; i < WHEELS; i++)
	{
		g_clear_weak_pointer (&self->looks[i].hub);
		g_clear_weak_pointer (&self->looks[i].wheel);
		g_clear_weak_pointer (&self->looks[i].tire);
		g_clear_pointer (&self->looks[i].flat, _lrg_tire_look_free);
		g_clear_pointer (&self->looks[i].chains, _lrg_chain_look_free);
	}
	g_clear_weak_pointer (&self->column);
	for (i = 0; i < G_N_ELEMENTS (self->pedals); i++)
		g_clear_weak_pointer (&self->pedals[i]);
	_lrg_car_doors_drop (&self->doors);
	self->looked = self->placed = FALSE;
}

static void
find_looks (LrgMotorVehicleComponent *self,
            LrgEntity3D              *entity,
            guint                     n_axles)
{
	static const gchar *const pedals[] = { "pedal-throttle", "pedal-brake", "pedal-clutch" };
	guint                     i;

	if (self->looked)
		return;
	self->looked = TRUE;
	for (i = 0; i < n_axles * 2; i++)
	{
		g_set_weak_pointer (&self->looks[i].hub, find_part (entity, "hub", i / 2, n_axles, i % 2));
		g_set_weak_pointer (&self->looks[i].wheel, find_part (entity, "wheel", i / 2, n_axles, i % 2));
		g_set_weak_pointer (&self->looks[i].tire, find_part (entity, "tire", i / 2, n_axles, i % 2));
	}
	_lrg_car_doors_find (&self->doors, entity);
	g_set_weak_pointer (&self->column, lrg_entity3d_find_child (entity, "steering-wheel", TRUE));
	if (self->column != NULL)
		lrg_entity3d_get_rotation (self->column, self->column_rest);
	for (i = 0; i < G_N_ELEMENTS (pedals); i++)
	{
		g_set_weak_pointer (&self->pedals[i], lrg_entity3d_find_child (entity, pedals[i], TRUE));
		if (self->pedals[i] != NULL)
			lrg_entity3d_get_position (self->pedals[i], self->pedal_rest[i]);
	}
}

/* What does not bend with the body: what turns on the hubs, and people. */
static gboolean
stays_whole (LrgEntity3D *entity,
             gpointer     data)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (data);
	guint                     i;

	for (i = 0; i < WHEELS; i++)
		if (entity == self->looks[i].hub || entity == self->looks[i].wheel || entity == self->looks[i].tire)
			return TRUE;
	return lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) != NULL;
}

/* Where the wheels are after a step, beside the body. */
static void
remember_places (LrgMotorVehicleComponent *self,
                 LrgDynamicsWorld         *physics,
                 guint                     body)
{
	LrgMotorWheel wheel;
	gfloat        at[3], turn[4], back[4], away[3];
	guint         i, k;

	if (!lrg_dynamics_world_get_position (physics, body, at, NULL) || !lrg_dynamics_world_get_orientation (physics, body, turn, NULL))
		return;
	lrg_math3d_quat_invert (turn, back);
	for (i = 0; i < WHEELS && lrg_motor_vehicle_get_wheel (self->vehicle, i / 2, i % 2, &wheel); i++)
	{
		Look *look = &self->looks[i];

		look->before = look->now;
		for (k = 0; k < 3; k++)
			away[k] = wheel.position[k] - at[k];
		lrg_math3d_quat_rotate_vector (back, away, look->now.at);
		lrg_math3d_quat_multiply (back, wheel.orientation, look->now.turn);
		look->now.rolled = wheel.turned;
		look->now.gives = 0.0f;
		if (wheel.on_ground && look->tire != NULL)
		{
			gdouble stands = 0.0;

			for (k = 0; k < 3; k++)
				stands += (gdouble) ((wheel.position[k] - wheel.contact[k]) * wheel.normal[k]);
			memcpy (look->now.normal, wheel.normal, sizeof look->now.normal);
			look->now.gives = (gfloat) MAX (lrg_tire_get_radius (lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2)) - stands, 0.0);
			/* it has just come down: from where it touches now */
			if (look->before.gives <= 0.0f)
				memcpy (look->before.normal, look->now.normal, sizeof look->before.normal);
		}
		else
			memcpy (look->now.normal, look->before.normal, sizeof look->now.normal);
		if (!self->placed)
			look->before = look->now;
		if (i == 0)
		{
			self->steer[0] = self->placed ? self->steer[1] : wheel.steer;
			self->steer[1] = wheel.steer;
		}
	}
	self->placed = TRUE;
}

/* Bends the mesh of a tire to the ground it stands on, once its wheel is in its place. */
static void
put_tire (LrgMotorVehicleComponent *self,
          Look                     *look,
          guint                     which,
          gfloat                    alpha)
{
	LrgTire     *tire = lrg_motor_vehicle_get_tire (self->vehicle, which / 2, which % 2);
	LrgTireSpec  spec;
	LrgTireShape shape;
	gfloat       turn[4], back[4], down[3], size;
	guint        k;

	if (tire == NULL)
		return;
	if (look->flat == NULL)
	{
		LrgComponent       *renderer = lrg_entity3d_get_component (look->tire, LRG_TYPE_MESH_RENDERER_COMPONENT);
		LrgMotorVehicleSpec whole;

		if (renderer == NULL)
			return;
		look->flat = _lrg_tire_look_new (LRG_MESH_RENDERER_COMPONENT (renderer));
		lrg_motor_vehicle_get_spec (self->vehicle, &whole);
		look->twin = (gfloat) whole.axles[which / 2].twin;
	}
	lrg_tire_get_spec (tire, &spec);
	shape.radius = (gfloat) lrg_tire_get_radius (tire);
	shape.rim = (gfloat) spec.rim_radius;
	shape.width = (gfloat) spec.width;
	shape.twin = look->twin;
	shape.stands = shape.radius - (look->before.gives + (look->now.gives - look->before.gives) * alpha);
	for (k = 0; k < 3; k++)
		down[k] = -(look->before.normal[k] + (look->now.normal[k] - look->before.normal[k]) * alpha);
	size = sqrtf (down[0] * down[0] + down[1] * down[1] + down[2] * down[2]);
	if (!(size > 0.1f))
		return;
	for (k = 0; k < 3; k++)
		down[k] /= size;
	lrg_entity3d_get_world_rotation (look->tire, turn);
	lrg_math3d_quat_invert (turn, back);
	lrg_math3d_quat_rotate_vector (back, down, shape.down);
	_lrg_tire_look_set (look->flat, &shape);
}

/* The body as its frame is now. */
static void
put_dents (LrgMotorVehicleComponent *self,
           LrgEntity3D              *entity)
{
	/* in the order of the panes of the look */
	static const gchar *const panes[LRG_CRUMPLE_PANES] = { "body/windscreen", "body/rear-window", "body/window-left", "body/window-right" };
	LrgCrumple      *frame = lrg_motor_vehicle_component_get_crumple (self);
	LrgCrumpleWheel  wheels[WHEELS];
	gdouble          broken[LRG_CRUMPLE_PANES] = { 0.0, 0.0, 0.0, 0.0 };
	guint            n = 0, i, k;
	LrgMotorVehicleSpec built;

	if (frame == NULL)
	{
		g_clear_pointer (&self->dents, _lrg_crumple_look_free);
		return;
	}
	if (self->dents == NULL)
	{
		/* it is measured with its doors shut */
		_lrg_car_doors_drop (&self->doors);
		self->dents = _lrg_crumple_look_new (entity, stays_whole, self);
		_lrg_car_doors_find (&self->doors, entity);
	}
	lrg_motor_vehicle_get_spec (self->vehicle, &built);
	for (i = 0; i < WHEELS; i++)
	{
		LrgTire     *tire = lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2);
		LrgTireSpec  spec;
		gdouble      place[3];

		if (tire == NULL)
			break;
		lrg_motor_vehicle_get_bent (self->vehicle, i / 2, i % 2, place, NULL, NULL);
		if (fabs (place[0]) + fabs (place[2]) < 0.01)
			continue;
		lrg_tire_get_spec (tire, &spec);
		for (k = 0; k < 3; k++)
			wheels[n].at[k] = (gdouble) self->looks[i].now.at[k];
		wheels[n].first[0] = built.axles[i / 2].along;
		wheels[n].first[1] = built.axles[i / 2].height;
		wheels[n].radius = lrg_tire_get_radius (tire);
		wheels[n++].half_width = 0.5 * spec.width;
	}
	for (i = 0; i < LRG_CRUMPLE_PANES && _lrg_car_crumple_is_broken (get_frame (self)); i++)
		broken[i] = _lrg_car_crumple_get_broken (get_frame (self), panes[i]);
	_lrg_crumple_look_set (self->dents, frame, wheels, n, broken);
}

static void
put_looks (LrgMotorVehicleComponent *self,
           LrgEntity3D              *entity,
           gfloat                    alpha)
{
	static const gfloat axle[3] = { 0.0f, 0.0f, -1.0f }, column[3] = { 0.0f, 1.0f, 0.0f };
	gfloat              at[3], turn[4], roll[4];
	guint               i, k;

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, turn);
	for (i = 0; i < WHEELS; i++)
	{
		Look       *look = &self->looks[i];
		gfloat      away[3], place[3], beside[4], whole[4], rolling[4];
		gdouble     rolled;

		if (look->hub == NULL && look->wheel == NULL)
			continue;
		for (k = 0; k < 3; k++)
			away[k] = look->before.at[k] + (look->now.at[k] - look->before.at[k]) * alpha;
		lrg_math3d_quat_rotate_vector (turn, away, place);
		for (k = 0; k < 3; k++)
			place[k] += at[k];
		lrg_math3d_quat_slerp (look->before.turn, look->now.turn, alpha, beside);
		lrg_math3d_quat_multiply (turn, beside, whole);
		if (look->hub != NULL)
		{
			lrg_entity3d_set_world_position (look->hub, place);
			lrg_entity3d_set_world_rotation (look->hub, whole);
		}
		if (look->wheel == NULL)
			continue;
		rolled = look->before.rolled + (look->now.rolled - look->before.rolled) * (gdouble) alpha;
		lrg_math3d_quat_from_axis_angle (axle, (gfloat) fmod (rolled, 2.0 * G_PI), roll);
		lrg_math3d_quat_multiply (whole, roll, rolling);
		lrg_entity3d_set_world_position (look->wheel, place);
		lrg_entity3d_set_world_rotation (look->wheel, rolling);
		if (look->tire != NULL && self->tires_give)
			put_tire (self, look, i, alpha);
	}
	self->wheel_angle = (gfloat) (STEERING_RATIO * (self->steer[0] + (self->steer[1] - self->steer[0]) * (gdouble) alpha) * 180.0 / G_PI);
	for (i = 0; i < G_N_ELEMENTS (self->pedals); i++)
	{
		const gdouble pressed = i == 0 ? self->controls.throttle : i == 1 ? self->controls.brake : self->controls.clutch;
		gfloat        way[3] = { (gfloat) (PEDAL_TRAVEL * pressed), 0.0f, 0.0f }, turned[4];
		guint         k;

		if (self->pedals[i] == NULL)
			continue;
		lrg_entity3d_get_rotation (self->pedals[i], turned);
		lrg_math3d_quat_rotate_vector (turned, way, way);
		for (k = 0; k < 3; k++)
			way[k] += self->pedal_rest[i][k];
		lrg_entity3d_set_position (self->pedals[i], way);
	}
	if (self->column != NULL)
	{
		gfloat turned[4];

		/* its axis points at the driver, for whom to the right is with the clock */
		lrg_math3d_quat_from_axis_angle (column, (gfloat) (-STEERING_RATIO * (self->steer[0] + (self->steer[1] - self->steer[0]) * (gdouble) alpha)), roll);
		lrg_math3d_quat_multiply (self->column_rest, roll, turned);
		lrg_entity3d_set_rotation (self->column, turned);
	}
}

/* =================================================================== * In the physics of a level
 * ========================================================================== */

static LrgRigidBodyComponent *
find_body (LrgMotorVehicleComponent *self,
           guint                    *id)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgRigidBodyComponent *body = NULL;

	*id = LRG_PHYSICS_NO_BODY;
	if (entity != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)))
		body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (body != NULL)
		*id = lrg_rigid_body_component_get_body_id (body);
	return body;
}

static gboolean lrg_motor_vehicle_component_load_state (LrgSimStateful *stateful, LrgStateBuffer *buffer, GError **error);

/* Puts @body on the wheels.  When it is only another body of the same vehicle, the
 * wheels, the engine and all go on as they were. */
static gboolean
take_body (LrgMotorVehicleComponent *self,
           LrgDynamicsWorld         *physics,
           guint                     body)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgStateBuffer) was = NULL;

	if (self->begun)
	{
		was = lrg_state_buffer_new ();
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->vehicle), was);
	}
	if (!lrg_motor_vehicle_def_prepare_body (self->def, physics, body, &error) || !lrg_motor_vehicle_attach (self->vehicle, physics, body, &error))
	{
		g_warning ("motor-vehicle3d: %s", error->message);
		return FALSE;
	}
	if (was != NULL && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->vehicle), was, &error))
	{
		g_warning ("motor-vehicle3d: %s", error->message);
		g_clear_error (&error);
	}
	/* a trailer has nothing to start */
	if (!self->begun && self->running && !lrg_motor_vehicle_def_get_towed (self->def, NULL, NULL))
		(void) lrg_motor_vehicle_start (self->vehicle);
	self->begun = TRUE;
	self->placed = FALSE;
	memset (self->has_sat, 0, sizeof self->has_sat);
	return TRUE;
}

static void
put_saved (LrgMotorVehicleComponent *self)
{
	g_autoptr(GBytes)         saved = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (saved);
	g_autoptr(GError)         error = NULL;

	if (!lrg_motor_vehicle_component_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("motor-vehicle3d: what was saved does not fit: %s", error->message);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) before;
	(void) now;
	let_go (LRG_MOTOR_VEHICLE_COMPONENT (client));
}

/* What a crash has just torn, handed to those it belongs to.  Handlers may do anything. */
static void
tell_breaks (LrgMotorVehicleComponent *self)
{
	GObject              *frame = get_frame (self);
	g_autoptr(GPtrArray)  names = NULL;
	const gchar          *name;
	gdouble               amount = 0.0;
	guint                 i;

	while ((name = _lrg_car_crumple_next_news (frame, &amount)) != NULL)
	{
		/* its system is off, the car has no such part, or it was worse before */
		if (lrg_motor_vehicle_component_get_fault (self, name) < amount)
			(void) lrg_motor_vehicle_component_set_fault (self, name, amount, NULL);
		if (names == NULL)
			names = g_ptr_array_new_with_free_func (g_free);
		g_ptr_array_add (names, g_strdup (name));
	}
	if (names == NULL)
		return;
	g_object_ref (self);
	for (i = 0; i < names->len; i++)
		g_signal_emit (self, signals[SIGNAL_BROKE], 0, g_ptr_array_index (names, i));
	g_object_unref (self);
}

/* Where they are before a step, for pictures between two. */
static void
remember_sat (LrgMotorVehicleComponent *self)
{
	guint i;

	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		LrgOccupant *is = lrg_motor_vehicle_component_get_occupant (self, (LrgOccupantSeat) i);

		self->has_sat[i] = is != NULL;
		if (is != NULL)
			lrg_occupant_read (is, &self->sat[i]);
		if (is != NULL && self->injuries)
		{
			LrgOccupantLoads loads;

			lrg_occupant_get_loads (is, &loads);
			lrg_occupant_loads_get_risks (&loads, &self->risked[i]);
		}
	}
}

/* What a crash does to those who sit in it.  Loads are the worst that there were, so a risk
 * only grows; somebody is hurt in the step in which it passes what their luck allows.  So
 * nothing has to be remembered, and a load goes on right.  Handlers may do anything. */
static void
tell_injuries (LrgMotorVehicleComponent *self)
{
	static const gchar *const where[] = { "head", "neck", "chest", "thigh" };
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gchar              *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
	const guint32             seed = lrg_hash_mix ((name != NULL ? g_str_hash (name) : 0u) ^ (guint32) self->luck);
	struct { guint seat, part; } hurt[LRG_OCCUPANT_SEAT_LAST * G_N_ELEMENTS (where)];
	guint                     i, k, n = 0;

	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		LrgOccupant     *is = self->has_sat[i] ? lrg_motor_vehicle_component_get_occupant (self, (LrgOccupantSeat) i) : NULL;
		LrgOccupantLoads loads;
		LrgOccupantRisks now;

		if (is == NULL)
			continue;
		lrg_occupant_get_loads (is, &loads);
		lrg_occupant_loads_get_risks (&loads, &now);
		for (k = 0; k < G_N_ELEMENTS (where); k++)
		{
			const LrgOccupantRisks *was = &self->risked[i];
			const gdouble           before[] = { was->head, was->neck, was->chest, was->femur }, after[] = { now.head, now.neck, now.chest, now.femur };
			/* never quite 0: the curves for neck, chest and thigh do not begin there */
			const gdouble           luck = 0.02 + 0.98 * (gdouble) lrg_hash_mix (seed + 0x9e3779b9u * (4u * i + k + 1u)) / 4294967296.0;

			if (before[k] <= luck && after[k] > luck)
			{
				hurt[n].seat = i;
				hurt[n++].part = k;
			}
		}
	}
	if (n == 0)
		return;
	g_object_ref (self);
	for (i = 0; i < n; i++)
	{
		LrgPersonComponent *sitter = self->sitters[hurt[i].seat];
		LrgEntity3D        *who = sitter != NULL ? lrg_component_get_entity (LRG_COMPONENT (sitter)) : NULL;
		LrgComponent       *wounds = who != NULL ? lrg_entity3d_get_component (who, LRG_TYPE_WOUND_COMPONENT) : NULL;
		/* a neck does not bleed.  The left thigh is as good as the right */
		const gchar        *region = hurt[i].part == 1 ? NULL : hurt[i].part == 3 ? ((seed >> hurt[i].seat) & 1u) != 0 ? "thigh.L" : "thigh.R" : where[hurt[i].part];

		if (wounds != NULL && region != NULL && lrg_component_get_enabled (wounds))
		{
			g_autoptr(LrgComponent) keep = g_object_ref (wounds);

			(void) lrg_wound_component_injure (LRG_WOUND_COMPONENT (keep), region, 1.0, seed + i);
		}
		g_signal_emit (self, signals[SIGNAL_INJURED], 0, hurt[i].seat, where[hurt[i].part]);
	}
	g_object_unref (self);
}

/* -- a car that is told how it stands -- */

/* a car that was put elsewhere does not fly there */
#define GUIDE_JUMP 6.0

/* Gives the body the speed that takes it to where it is to be after this step, so that others
 * that it meets are pushed as by a car. */
static void
guide_before (LrgMotorVehicleComponent *self,
              LrgDynamicsWorld         *physics,
              guint                     body,
              gfloat                    dt)
{
	Guide                 *guide = self->guide;
	const LrgVehicleShown *to = &guide->shown;
	LrgSolverBody          is;
	gfloat                 at[3], turn[4], back[4], goes[3], spins[3], arm[3], place[3], wants[4], over[4], gravity[3];
	gdouble                away = 0.0, size;
	guint                  k;

	if (guide->body != body)
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_motor_vehicle_def_prepare_body (self->def, physics, body, &error))
			g_warning ("motor-vehicle3d: %s", error->message);
		guide->body = body;
		guide->there = FALSE;
	}
	if (!guide->any || !lrg_dynamics_world_get_solver_body (physics, body, &is, NULL) ||
	    !lrg_dynamics_world_get_position (physics, body, at, NULL) || !lrg_dynamics_world_get_orientation (physics, body, turn, NULL))
		return;
	for (k = 0; k < 3; k++)
	{
		place[k] = (gfloat) to->at[k];
		away += ((gdouble) at[k] - to->at[k]) * ((gdouble) at[k] - to->at[k]);
	}
	for (k = 0; k < 4; k++)
		wants[k] = (gfloat) to->turn[k];
	if (!guide->there || sqrt (away) > GUIDE_JUMP)
	{
		const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

		(void) lrg_dynamics_world_set_pose (physics, body, place, wants, NULL);
		(void) lrg_dynamics_world_set_linear_velocity (physics, body, none, NULL);
		(void) lrg_dynamics_world_set_angular_velocity (physics, body, none, NULL);
		memcpy (at, place, sizeof at);
		memcpy (turn, wants, sizeof turn);
		self->placed = FALSE;
		guide->there = TRUE;
	}
	lrg_math3d_quat_invert (turn, back);
	lrg_math3d_quat_multiply (wants, back, over);
	size = sqrt ((gdouble) (over[0] * over[0] + over[1] * over[1] + over[2] * over[2]));
	for (k = 0; k < 3; k++)
	{
		/* a small turn; a large one is not done in a step */
		const gdouble way = size > 1e-9 ? over[k] / size * (over[3] < 0.0f ? -1.0 : 1.0) : 0.0;

		spins[k] = (gfloat) (way * 2.0 * atan2 (size, fabs ((gdouble) over[3])) / (gdouble) dt);
	}
	lrg_math3d_quat_rotate_vector (turn, is.com_local, arm);
	lrg_dyn_world_get_gravity (physics, gravity);
	goes[0] = spins[1] * arm[2] - spins[2] * arm[1];
	goes[1] = spins[2] * arm[0] - spins[0] * arm[2];
	goes[2] = spins[0] * arm[1] - spins[1] * arm[0];
	/* what the world adds for its weight is taken off before */
	for (k = 0; k < 3; k++)
		goes[k] += (place[k] - at[k]) / dt - gravity[k] * dt;
	(void) lrg_dynamics_world_set_linear_velocity (physics, body, goes, NULL);
	(void) lrg_dynamics_world_set_angular_velocity (physics, body, spins, NULL);
}

static void
guide_after (LrgMotorVehicleComponent *self,
             LrgDynamicsWorld         *physics,
             guint                     body,
             gfloat                    dt)
{
	LrgVehicleShown now;
	gfloat          at[3], turn[4];
	guint           k;

	if (!self->guide->any || !lrg_dynamics_world_get_position (physics, body, at, NULL) || !lrg_dynamics_world_get_orientation (physics, body, turn, NULL))
		return;
	now = self->guide->shown;
	for (k = 0; k < 3; k++)
		now.at[k] = (gdouble) at[k];
	for (k = 0; k < 4; k++)
		now.turn[k] = (gdouble) turn[k];
	_lrg_motor_vehicle_show (self->vehicle, physics, body, &now, (gdouble) dt);
	if (self->systems != NULL)
	{
		LrgCarCase          of;
		LrgMotorVehicleSpec spec;
		LrgMotorControls    controls;

		lay_out_case (self, &of, &spec, &controls, &self->reading);
		_lrg_car_begin_reading (&of);
	}
	remember_places (self, physics, body);
}

void
_lrg_motor_vehicle_component_set_guided (LrgMotorVehicleComponent *self,
                                         gboolean                  guided)
{
	if (guided == (self->guide != NULL))
		return;
	let_go (self);
	if (!guided)
	{
		g_clear_pointer (&self->guide, g_free);
		return;
	}
	self->guide = g_new0 (Guide, 1);
	self->guide->body = LRG_PHYSICS_NO_BODY;
}

void
_lrg_motor_vehicle_component_show (LrgMotorVehicleComponent *self,
                                   const LrgVehicleShown    *shown)
{
	if (self->guide == NULL)
		return;
	self->guide->shown = *shown;
	self->guide->any = TRUE;
	self->controls = shown->input.controls;
	self->switches.lights = shown->input.lights;
	self->switches.indicator = shown->input.indicator;
	self->switches.hazard = shown->input.hazard;
	self->switches.horn = shown->input.horn;
	self->switches.wipers = shown->input.wipers;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (client);
	LrgDynamicsWorld         *has = NULL;
	LrgCarCase                of;
	LrgMotorVehicleSpec       spec;
	LrgMotorControls          controls;
	guint                     body;

	(void) find_body (self, &body);
	if (body == LRG_PHYSICS_NO_BODY)
	{
		let_go (self);
		return;
	}
	if (body == self->refused || !ensure_vehicle (self))
		return;
	if (self->guide != NULL)
	{
		ask_switches (self);
		_lrg_car_doors_step (&self->doors, (gdouble) dt);
		self->blinking = self->switches.hazard || self->switches.indicator != 0 ? self->blinking + (gdouble) dt : 0.0;
		guide_before (self, physics, body, dt);
		return;
	}
	if ((lrg_motor_vehicle_get_body (self->vehicle, &has) != body || has != physics) && !take_body (self, physics, body))
	{
		/* said once; another body may be better */
		self->refused = body;
		return;
	}
	if (self->saved != NULL)
		put_saved (self);
	ask_switches (self);
	lrg_motor_vehicle_forget_work (self->vehicle);
	/* seen only, so nobody saves it */
	_lrg_car_doors_step (&self->doors, (gdouble) dt);
	self->blinking = self->switches.hazard || self->switches.indicator != 0 ? self->blinking + (gdouble) dt : 0.0;
	if (self->systems == NULL)
	{
		lrg_motor_vehicle_set_controls (self->vehicle, &self->controls);
		return;
	}
	remember_sat (self);
	feel_air (self);
	lay_out_case (self, &of, &spec, &controls, &self->reading);
	_lrg_car_begin_reading (&of);
	_lrg_car_systems_before (self->systems, &of, (gdouble) dt);
	if (get_frame (self) != NULL)
		self->reading.clearness *= 1.0 - HIDES * _lrg_car_crumple_get_broken (get_frame (self), "body/windscreen");
	lrg_motor_vehicle_set_controls (self->vehicle, &controls);
	tell_breaks (self);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (client);
	guint                     body;

	if (self->vehicle == NULL)
		return;
	if (self->guide != NULL)
	{
		(void) find_body (self, &body);
		if (body != LRG_PHYSICS_NO_BODY)
			guide_after (self, physics, body, dt);
		return;
	}
	if (self->systems != NULL)
	{
		LrgCarCase          of;
		LrgMotorVehicleSpec spec;
		LrgMotorControls    controls;

		lay_out_case (self, &of, &spec, &controls, &self->reading);
		of.stepped = _lrg_motor_vehicle_take_stepped (self->vehicle);
		_lrg_car_systems_after (self->systems, &of, (gdouble) dt);
	}
	body = lrg_motor_vehicle_get_body (self->vehicle, NULL);
	if (body != LRG_PHYSICS_NO_BODY)
		remember_places (self, physics, body);
	if (self->systems != NULL && self->injuries)
		tell_injuries (self);
}

static void
client_interpolate (GObject          *client,
                    LrgDynamicsWorld *physics,
                    gfloat            alpha)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (client);
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgRigidBodyComponent    *body;
	LrgMotorVehicleSpec       spec;
	guint                     id;

	(void) physics;
	if (!self->placed || entity == NULL)
		return;
	if (!self->looked)
	{
		lrg_motor_vehicle_get_spec (self->vehicle, &spec);
		find_looks (self, entity, spec.n_axles);
	}
	put_dents (self, entity);
	_lrg_car_doors_put (&self->doors);
	body = find_body (self, &id);
	self->between = body != NULL && !lrg_rigid_body_component_get_interpolate (body) ? 1.0f : alpha;
	put_looks (self, entity, self->between);
}

gboolean
_lrg_motor_vehicle_component_read_seat (LrgMotorVehicleComponent *self,
                                        LrgOccupantSeat           seat,
                                        LrgOccupantReading       *out)
{
	LrgOccupant              *is = lrg_motor_vehicle_component_get_occupant (self, seat);
	const LrgOccupantReading *was = &self->sat[seat];
	const gdouble             t = CLAMP ((gdouble) self->between, 0.0, 1.0);
	guint                     i;

	if (is == NULL)
		return FALSE;
	lrg_occupant_read (is, out);
	if (!self->has_sat[seat] || t >= 1.0 || (!out->moves && !was->moves))
		return TRUE;
	for (i = 0; i < 3; i++)
	{
		out->pelvis[i] += (1.0 - t) * (was->pelvis[i] - out->pelvis[i]);
		out->chest[i] += (1.0 - t) * (was->chest[i] - out->chest[i]);
		out->neck[i] += (1.0 - t) * (was->neck[i] - out->neck[i]);
		out->head[i] += (1.0 - t) * (was->head[i] - out->head[i]);
	}
	for (i = 0; i < 6; i++)
		out->hands[i] += (1.0 - t) * (was->hands[i] - out->hands[i]);
	if (was->bag_fired)
	{
		out->bag_age += (1.0 - t) * (was->bag_age - out->bag_age);
		out->bag_fill += (1.0 - t) * (was->bag_fill - out->bag_fill);
	}
	return TRUE;
}

void
_lrg_motor_vehicle_component_seat (LrgMotorVehicleComponent *self,
                                   LrgOccupantSeat           seat,
                                   LrgPersonComponent       *sitter)
{
	g_set_weak_pointer (&self->sitters[seat], sitter);
}

/* Where a tire says so, however it came by them */
static void
collect_chains (LrgMotorVehicleComponent *self,
                LrgComponent             *component,
                LrgRenderList            *list)
{
	LrgMotorVehicleSpec whole;
	gboolean            asked = FALSE;
	guint               i;

	for (i = 0; i < WHEELS && self->vehicle != NULL; i++)
	{
		Look       *look = &self->looks[i];
		LrgTire    *tire = look->tire != NULL ? lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2) : NULL;
		LrgTireSpec spec;

		if (tire == NULL || !lrg_tire_get_chains (tire))
		{
			g_clear_pointer (&look->chains, _lrg_chain_look_free);
			continue;
		}
		if (!asked)
			lrg_motor_vehicle_get_spec (self->vehicle, &whole);
		asked = TRUE;
		if (look->chains == NULL)
			look->chains = _lrg_chain_look_new ();
		lrg_tire_get_spec (tire, &spec);
		_lrg_chain_look_collect (look->chains, component, look->tire, (gfloat) lrg_tire_get_radius (tire), (gfloat) spec.width, (gfloat) spec.rim_radius,
		                         (gfloat) whole.axles[i / 2].twin, list);
	}
}

/* Belts, airbags and chains; everything else of a car draws itself. */
static void
lrg_motor_vehicle_component_collect_render (LrgComponent  *component,
                                            LrgRenderList *list)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (component);
	guint                     i;

	collect_chains (self, component, list);
	if (self->systems == NULL)
	{
		g_clear_pointer (&self->restraints, _lrg_restraint_look_free);
		return;
	}
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		LrgOccupantReading now;

		if (!_lrg_motor_vehicle_component_read_seat (self, (LrgOccupantSeat) i, &now))
			continue;
		if (self->restraints == NULL)
			self->restraints = _lrg_restraint_look_new ();
		_lrg_restraint_look_collect (self->restraints, component, lrg_motor_vehicle_component_get_occupant (self, (LrgOccupantSeat) i), (LrgOccupantSeat) i, &now,
		                             self->sitters[i], list);
	}
}

static const LrgPhysicsClientClass vehicle_client = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	client_interpolate
};

static void
lrg_motor_vehicle_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (component);

	self->home = world;
	/* after the bodies and whatever holds on to them */
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &vehicle_client);
}

static void
lrg_motor_vehicle_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	let_go (self);
	drop_looks (self);
	self->home = NULL;
}

/* =================================================================== * Saving
 * ========================================================================== */

static gboolean
get_body (LrgMotorVehicleComponent *self,
          LrgBodyState             *out)
{
	LrgDynamicsWorld *physics = NULL;
	const guint       body = self->vehicle != NULL ? lrg_motor_vehicle_get_body (self->vehicle, &physics) : LRG_PHYSICS_NO_BODY;

	return _lrg_body_state_get (physics, body, out);
}

/* -- what LrgVehicleNet and LrgVehicleReplica want to know -- */

gboolean
_lrg_motor_vehicle_component_look_at (LrgMotorVehicleComponent *self,
                                      LrgVehicleShown          *out)
{
	LrgDynamicsWorld *physics = NULL;
	const guint       body = self->vehicle != NULL ? lrg_motor_vehicle_get_body (self->vehicle, &physics) : LRG_PHYSICS_NO_BODY;
	LrgSolverBody     is;
	LrgMotorReading   reading;
	LrgMotorWheel     wheel;
	gfloat            at[3], turn[4], arm[3];
	guint             i;

	if (physics == NULL || body == LRG_PHYSICS_NO_BODY || !lrg_dynamics_world_get_solver_body (physics, body, &is, NULL) ||
	    !lrg_dynamics_world_get_position (physics, body, at, NULL) || !lrg_dynamics_world_get_orientation (physics, body, turn, NULL))
		return FALSE;
	memset (out, 0, sizeof *out);
	lrg_math3d_quat_rotate_vector (turn, is.com_local, arm);
	for (i = 0; i < 3; i++)
	{
		const guint a = (i + 1) % 3, b = (i + 2) % 3;

		out->at[i] = (gdouble) at[i];
		out->spin[i] = (gdouble) is.angular_velocity[i];
		/* of the origin, not of the middle of its mass */
		out->speed[i] = (gdouble) (is.linear_velocity[i] - (is.angular_velocity[a] * arm[b] - is.angular_velocity[b] * arm[a]));
	}
	for (i = 0; i < 4; i++)
		out->turn[i] = (gdouble) turn[i];
	lrg_motor_vehicle_read (self->vehicle, &reading);
	out->rack = _lrg_motor_vehicle_get_rack (self->vehicle);
	out->rpm = reading.rpm;
	out->gear = reading.gear;
	out->running = reading.running;
	lrg_motor_input_take (&out->input, self);
	for (i = 0; i < LRG_VEHICLE_WIRE_WHEELS && lrg_motor_vehicle_get_wheel (self->vehicle, i / 2, i % 2, &wheel); i++)
	{
		LrgVehicleShownWheel *to = &out->wheels[i];

		to->height = wheel.height;
		to->spin = wheel.spin;
		to->turned = wheel.turned;
		to->slides = wheel.on_ground ? wheel.slide_speed : 0.0;
		to->load = wheel.load;
		to->thrown = wheel.thrown;
		to->on_ground = wheel.on_ground;
	}
	out->n_wheels = i;
	return TRUE;
}

gboolean
_lrg_motor_vehicle_component_get_body (LrgMotorVehicleComponent *self,
                                       LrgBodyState             *out)
{
	return get_body (self, out);
}

gboolean
_lrg_motor_vehicle_component_put_body (LrgMotorVehicleComponent *self,
                                       const LrgBodyState       *state)
{
	LrgDynamicsWorld *physics = NULL;
	const guint       body = self->vehicle != NULL ? lrg_motor_vehicle_get_body (self->vehicle, &physics) : LRG_PHYSICS_NO_BODY;

	if (physics == NULL || body == LRG_PHYSICS_NO_BODY)
		return FALSE;
	_lrg_body_state_put (physics, body, state);
	return TRUE;
}

gboolean
_lrg_motor_vehicle_component_get_slow (LrgMotorVehicleComponent *self,
                                       LrgVehicleSlow           *out)
{
	LrgMotorVehicleSpec spec;
	LrgMotorReading     reading;
	LrgTire            *tire;
	LrgCrumple         *frame;
	g_auto(GStrv)       faults = NULL;
	guint               i, k;

	memset (out, 0, sizeof *out);
	if (!ensure_vehicle (self))
		return FALSE;
	lrg_motor_vehicle_get_spec (self->vehicle, &spec);
	lrg_motor_vehicle_read (self->vehicle, &reading);
	out->fuel = spec.tank > 0.0 ? CLAMP (reading.fuel / spec.tank, 0.0, 1.0) : 0.0;
	out->charge = CLAMP (reading.charge, 0.0, 1.0);
	for (i = 0; i < LRG_VEHICLE_WIRE_WHEELS && (tire = lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2)) != NULL; i++)
	{
		out->pressure[i] = lrg_tire_get_pressure (tire);
		lrg_motor_vehicle_get_bent (self->vehicle, i / 2, i % 2, out->bent[i], &out->bent[i][3], &out->bent[i][4]);
	}
	out->n_wheels = i;
	if (self->systems == NULL)
		return TRUE;
	faults = lrg_motor_vehicle_component_list_faults (self);
	for (i = 0; faults[i] != NULL && i < LRG_VEHICLE_WIRE_FAULTS; i++)
		out->faults[i] = lrg_motor_vehicle_component_get_fault (self, faults[i]);
	out->n_faults = i;
	frame = lrg_motor_vehicle_component_get_crumple (self);
	if (frame != NULL)
	{
		gdouble  most = 0.0, at[3], first[3];

		for (i = 0; i < LRG_VEHICLE_WIRE_DENTS && lrg_crumple_get_node (frame, i, at, first, NULL); i++)
			for (k = 0; k < 3; k++)
			{
				out->dents[i][k] = at[k] - first[k];
				most = MAX (most, fabs (out->dents[i][k]));
			}
		/* less is the frame that swings, and nothing that one sees */
		out->n_dents = most > 0.005 ? i : 0;
	}
	return TRUE;
}

void
_lrg_motor_vehicle_component_put_slow (LrgMotorVehicleComponent *self,
                                       const LrgVehicleSlow     *slow)
{
	LrgMotorVehicleSpec spec;
	LrgTire            *tire;
	LrgCrumple         *frame;
	g_auto(GStrv)       faults = NULL;
	guint               i;

	if (!ensure_vehicle (self))
		return;
	ask_switches (self);
	lrg_motor_vehicle_get_spec (self->vehicle, &spec);
	lrg_motor_vehicle_set_fuel (self->vehicle, slow->fuel * spec.tank);
	if (spec.power != LRG_MOTOR_POWER_COMBUSTION && spec.power != LRG_MOTOR_POWER_NONE)
		lrg_motor_vehicle_set_charge (self->vehicle, slow->charge);
	for (i = 0; i < slow->n_wheels && (tire = lrg_motor_vehicle_get_tire (self->vehicle, i / 2, i % 2)) != NULL; i++)
	{
		(void) lrg_tire_set_pressure (tire, slow->pressure[i]);
		lrg_motor_vehicle_bend_wheel (self->vehicle, i / 2, i % 2, slow->bent[i], slow->bent[i][3], slow->bent[i][4]);
	}
	if (self->systems == NULL)
		return;
	/* before the faults: a frame that is made new has new panes too */
	frame = lrg_motor_vehicle_component_get_crumple (self);
	if (frame != NULL && slow->n_dents == 0)
	{
		gdouble at[3], first[3];
		gboolean moved = FALSE;

		for (i = 0; !moved && lrg_crumple_get_node (frame, i, at, first, NULL); i++)
			moved = fabs (at[0] - first[0]) + fabs (at[1] - first[1]) + fabs (at[2] - first[2]) > 0.015;
		if (moved)
			lrg_crumple_reset (frame);
	}
	for (i = 0; frame != NULL && lrg_crumple_get_n_nodes (frame) == slow->n_dents && i < slow->n_dents; i++)
		_lrg_crumple_put_node (frame, i, slow->dents[i]);
	/* another list is that of other systems */
	faults = lrg_motor_vehicle_component_list_faults (self);
	for (i = 0; g_strv_length (faults) == slow->n_faults && i < slow->n_faults; i++)
		if (fabs (lrg_motor_vehicle_component_get_fault (self, faults[i]) - slow->faults[i]) > 0.5 / 255.0)
			(void) lrg_motor_vehicle_component_set_fault (self, faults[i], slow->faults[i], NULL);
}

void
_lrg_motor_vehicle_component_set_aside (LrgMotorVehicleComponent *self,
                                        const gfloat             *offset,
                                        const gfloat             *turn)
{
	guint                  id;
	LrgRigidBodyComponent *body = find_body (self, &id);

	if (body != NULL)
		_lrg_rigid_body_component_set_aside (body, offset, turn);
}

static const gchar *
lrg_motor_vehicle_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "motor-vehicle";
}

static void
write_switches (const LrgCarSwitches *is,
                LrgStateBuffer       *buffer)
{
	guint i;

	lrg_state_buffer_write_uint32 (buffer, (guint32) is->lights);
	lrg_state_buffer_write_int32 (buffer, is->indicator);
	lrg_state_buffer_write_uint32 (buffer, is->wipers);
	lrg_state_buffer_write_uint32 (buffer, (is->hazard ? 1u : 0u) | (is->horn ? 2u : 0u) | (is->washer ? 4u : 0u) | (is->recirculate ? 8u : 0u) |
	                               (is->cooler ? 16u : 0u) | (is->rear_heater ? 32u : 0u));
	lrg_state_buffer_write_double (buffer, is->blower);
	lrg_state_buffer_write_double (buffer, is->warmth);
	lrg_state_buffer_write_double (buffer, is->screen);
	for (i = 0; i < LRG_CAR_WINDOWS; i++)
		lrg_state_buffer_write_double (buffer, is->windows[i]);
}

static gboolean
read_switches (LrgCarSwitches  *is,
               LrgStateBuffer  *buffer,
               GError         **error)
{
	gdouble shares[3 + LRG_CAR_WINDOWS];
	guint32 lights, bits;
	guint   i;

	memset (is, 0, sizeof *is);
	lights = lrg_state_buffer_read_uint32 (buffer);
	is->indicator = lrg_state_buffer_read_int32 (buffer);
	is->wipers = lrg_state_buffer_read_uint32 (buffer);
	bits = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < G_N_ELEMENTS (shares); i++)
		shares[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (shares) && shares[i] >= 0.0 && shares[i] <= 1.0; i++)
		;
	if (i < G_N_ELEMENTS (shares) || lights > LRG_CAR_LIGHTS_HIGH || is->indicator < -1 || is->indicator > 1 || is->wipers > 3 || bits > 63)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "Switches cannot be turned to that");
		return FALSE;
	}
	is->lights = (LrgCarLights) lights;
	is->hazard = (bits & 1u) != 0;
	is->horn = (bits & 2u) != 0;
	is->washer = (bits & 4u) != 0;
	is->recirculate = (bits & 8u) != 0;
	is->cooler = (bits & 16u) != 0;
	is->rear_heater = (bits & 32u) != 0;
	is->blower = shares[0];
	is->warmth = shares[1];
	is->screen = shares[2];
	for (i = 0; i < LRG_CAR_WINDOWS; i++)
		is->windows[i] = shares[3 + i];
	return TRUE;
}

static guint
list_motor (LrgMotorReading  *is,
            gdouble         **out)
{
	guint n = 0;

	out[n++] = &is->speed;
	out[n++] = &is->dial_speed;
	out[n++] = &is->rpm;
	out[n++] = &is->fuel;
	out[n++] = &is->fuel_flow;
	out[n++] = &is->engine_torque;
	out[n++] = &is->charge;
	out[n++] = &is->motor_torque;
	out[n++] = &is->battery_power;
	out[n++] = &is->steer_torque;
	out[n++] = &is->forward;
	out[n++] = &is->aside;
	return n;
}

#define MOTOR_NUMBERS 12

/* The weather that it last looked at, and what was read last: a step after a load is that
 * without one. */
static void
write_air (LrgMotorVehicleComponent *self,
           LrgStateBuffer           *buffer)
{
	const LrgConditions *air = &self->outside;
	LrgMotorReading      motor;
	gdouble             *numbers[MOTOR_NUMBERS];
	guint                i, n;

	lrg_state_buffer_write_uint32 (buffer, self->aired);
	lrg_state_buffer_write_double (buffer, self->reading.odometer);
	lrg_state_buffer_write_double (buffer, air->temperature);
	lrg_state_buffer_write_double (buffer, air->humidity);
	lrg_state_buffer_write_double (buffer, air->wind[0]);
	lrg_state_buffer_write_double (buffer, air->wind[1]);
	lrg_state_buffer_write_double (buffer, air->wind[2]);
	lrg_state_buffer_write_double (buffer, air->rain);
	lrg_state_buffer_write_double (buffer, air->sun);
	lrg_state_buffer_write_double (buffer, air->clouds);
	lrg_state_buffer_write_double (buffer, air->cover);
	lrg_state_buffer_write_double (buffer, air->indoors);
	lrg_state_buffer_write_double (buffer, air->water);
	lrg_motor_vehicle_read (self->vehicle, &motor);
	n = list_motor (&motor, numbers);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_int32 (buffer, motor.gear);
	lrg_state_buffer_write_uint32 (buffer, motor.wheels_down);
	lrg_state_buffer_write_boolean (buffer, motor.running);
}

static gboolean
read_air (LrgMotorVehicleComponent  *self,
          LrgStateBuffer            *buffer,
          GError                   **error)
{
	LrgConditions   air;
	LrgMotorReading motor;
	guint32         aired;
	gdouble         metres, is[11], *numbers[MOTOR_NUMBERS];
	gboolean        sane = TRUE;
	guint           i, n;

	aired = lrg_state_buffer_read_uint32 (buffer);
	metres = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < G_N_ELEMENTS (is); i++)
		is[i] = lrg_state_buffer_read_double (buffer);
	memset (&motor, 0, sizeof motor);
	n = list_motor (&motor, numbers);
	for (i = 0; i < n; i++)
	{
		*numbers[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (*numbers[i]) <= 1e12;
	}
	motor.gear = lrg_state_buffer_read_int32 (buffer);
	motor.wheels_down = lrg_state_buffer_read_uint32 (buffer);
	motor.running = lrg_state_buffer_read_boolean (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (is) && isfinite (is[i]); i++)
		;
	if (!sane || ABS (motor.gear) > 100 || motor.wheels_down > LRG_MOTOR_VEHICLE_AXLES * 2 || i < G_N_ELEMENTS (is) || aired >= AIRING || !(metres >= 0.0 && metres < 1e12) || !(is[0] > 0.0 && is[0] < 2000.0))
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "There is no such weather");
		return FALSE;
	}
	air.temperature = is[0];
	air.humidity = is[1];
	air.wind[0] = is[2];
	air.wind[1] = is[3];
	air.wind[2] = is[4];
	air.rain = is[5];
	air.sun = is[6];
	air.clouds = is[7];
	air.cover = is[8];
	air.indoors = is[9];
	air.water = is[10];
	self->outside = air;
	self->aired = aired;
	self->reading.odometer = metres;
	if (self->vehicle != NULL)
		_lrg_motor_vehicle_put_reading (self->vehicle, &motor);
	return TRUE;
}

static void
lrg_motor_vehicle_component_save_state (LrgSimStateful *stateful,
                                        LrgStateBuffer *buffer)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (stateful);
	const LrgMotorControls   *is = &self->controls;
	const gboolean            there = ensure_vehicle (self);
	LrgBodyState              body;
	const gboolean            has_body = there && get_body (self, &body);
	const LrgCarSwitches      none = { 0 };
	/* nothing switched on and no system: a save is as it was before there were any */
	const guint8              extra = (guint8) ((_lrg_car_doors_are_any (&self->doors) ? SAVED_DOORS : 0) | (self->people != 1u || self->unbelted != 0 ? SAVED_PEOPLE : 0) |
	                                             (there && self->setup != NULL && lrg_vehicle_setup_get_n_set (self->setup) > 0 ? SAVED_SETUP : 0));
	const gboolean            more = extra != 0 || self->systems != NULL || memcmp (&none, &self->switches, sizeof none) != 0;

	lrg_state_buffer_write_uint32 (buffer, extra != 0 ? STATE_VERSION_MORE : more ? STATE_VERSION_CAR : STATE_VERSION);
	if (extra != 0)
		lrg_state_buffer_write_uint8 (buffer, extra);
	if ((extra & SAVED_DOORS) != 0)
		_lrg_car_doors_save (&self->doors, buffer);
	if ((extra & SAVED_PEOPLE) != 0)
	{
		lrg_state_buffer_write_uint8 (buffer, (guint8) self->people);
		lrg_state_buffer_write_uint8 (buffer, (guint8) self->unbelted);
	}
	if ((extra & SAVED_SETUP) != 0)
	{
		g_autofree gchar *setup = lrg_vehicle_setup_write (self->setup);

		lrg_state_buffer_write_string (buffer, setup);
	}
	lrg_state_buffer_write_double (buffer, is->throttle);
	lrg_state_buffer_write_double (buffer, is->brake);
	lrg_state_buffer_write_double (buffer, is->clutch);
	lrg_state_buffer_write_double (buffer, is->steer);
	lrg_state_buffer_write_double (buffer, is->hand_brake);
	lrg_state_buffer_write_boolean (buffer, is->ignition);
	lrg_state_buffer_write_boolean (buffer, is->starter);
	lrg_state_buffer_write_boolean (buffer, self->begun);
	lrg_state_buffer_write_boolean (buffer, there);
	lrg_state_buffer_write_boolean (buffer, has_body);
	if (has_body)
		_lrg_body_state_write (&body, buffer);
	if (there)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->vehicle), buffer);
	if (more)
	{
		write_switches (&self->switches, buffer);
		lrg_state_buffer_write_boolean (buffer, self->systems != NULL);
		if (self->systems != NULL)
		{
			write_air (self, buffer);
			_lrg_car_systems_save (self->systems, buffer);
		}
	}
}

/* What is switched on and the systems of the car.  Which there are is said here and now:
 * others that were saved are passed over, and those that were not begin anew. */
static gboolean
load_car (LrgMotorVehicleComponent  *self,
          gboolean                   saved,
          LrgStateBuffer            *buffer,
          GError                   **error)
{
	LrgCarSwitches      switches = { 0 };
	g_autofree guint   *none = NULL;
	LrgCarCase          of;
	LrgMotorVehicleSpec spec;
	LrgMotorControls    controls;
	LrgConditions       now = self->outside;
	guint               aired = self->aired, n;
	gboolean            had = FALSE;

	if (saved)
	{
		if (!read_switches (&switches, buffer, error))
			return FALSE;
		had = lrg_state_buffer_read_boolean (buffer);
		if (had && !read_air (self, buffer, error))
			return FALSE;
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	self->switches = switches;
	if (self->vehicle == NULL)
		return TRUE;
	/* they have to be there to take what was saved of them */
	now = self->outside;
	aired = self->aired;
	self->asked_once = FALSE;
	ask_switches (self);
	if (!had && self->systems == NULL)
		return TRUE;
	if (had)
	{
		self->outside = now;
		self->aired = aired;
	}
	lay_out_case (self, &of, &spec, &controls, &self->reading);
	if (self->systems != NULL && had)
		return _lrg_car_systems_load (self->systems, &of, buffer, error);
	if (had)
	{
		LrgCarSystems *passing = _lrg_car_systems_new ();
		gboolean       good = _lrg_car_systems_load (passing, &of, buffer, error);

		_lrg_car_systems_free (passing);
		return good;
	}
	(void) _lrg_car_system_list (&n);
	none = g_new0 (guint, n + 1);
	_lrg_car_systems_choose (self->systems, &of, none);
	self->asked_once = FALSE;
	ask_switches (self);
	return TRUE;
}

/* Whether @text, that was saved, sets anything otherwise than it is; %NULL sets nothing. */
static gboolean
has_other_setup (LrgMotorVehicleComponent *self,
                 const gchar              *text)
{
	g_autofree gchar *is = self->setup != NULL && lrg_vehicle_setup_get_n_set (self->setup) > 0 ? lrg_vehicle_setup_write (self->setup) : NULL;

	return g_strcmp0 (is, text) != 0;
}

static gboolean
load_other_setup (LrgMotorVehicleComponent  *self,
                  const gchar               *text,
                  GError                   **error)
{
	g_autoptr(LrgVehicleSetup) setup = NULL;

	if (text != NULL)
	{
		setup = lrg_vehicle_setup_new_from_data (self->plain, text, -1, "a saved setup", error);
		if (setup == NULL)
			return FALSE;
	}
	return put_setup (self, setup, error);
}

/* A state that turned out to be damaged after its setup was put in. */
static void
go_back (LrgMotorVehicleComponent *self,
         LrgVehicleSetup          *had,
         LrgStateBuffer           *before)
{
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(GBytes)         bytes = NULL;

	if (before == NULL)
		return;
	bytes = lrg_state_buffer_to_bytes (before);
	from = lrg_state_buffer_new_from_bytes (bytes);
	if (put_setup (self, had, NULL))
		(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), from, NULL);
}

static gboolean
lrg_motor_vehicle_component_load_state (LrgSimStateful  *stateful,
                                        LrgStateBuffer  *buffer,
                                        GError         **error)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (stateful);
	LrgMotorControls          is;
	guint32                   version;
	guint                     people = 1u, unbelted = 0;
	gboolean                  begun, there, has_body;
	LrgBodyState              body, now;
	LrgCarDoors               doors;
	g_autofree gchar         *setup = NULL;
	g_autoptr(LrgStateBuffer) before = NULL;
	g_autoptr(LrgVehicleSetup) had = NULL;

	memset (&is, 0, sizeof is);
	version = lrg_state_buffer_read_uint32 (buffer);
	memset (&doors, 0, sizeof doors);
	if (version == STATE_VERSION_MORE)
	{
		const guint8 extra = lrg_state_buffer_read_uint8 (buffer);

		if ((extra & SAVED_DOORS) != 0 && !_lrg_car_doors_load (&doors, buffer, error))
			return FALSE;
		if ((extra & SAVED_PEOPLE) != 0)
		{
			people = lrg_state_buffer_read_uint8 (buffer);
			unbelted = lrg_state_buffer_read_uint8 (buffer);
		}
		if ((extra & SAVED_SETUP) != 0)
			setup = lrg_state_buffer_read_string (buffer);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (extra == 0 || (extra & ~(SAVED_DOORS | SAVED_PEOPLE | SAVED_SETUP)) != 0 || people > 3u || unbelted > 3u)
		{
			g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "This is not the state of this vehicle");
			return FALSE;
		}
	}
	is.throttle = lrg_state_buffer_read_double (buffer);
	is.brake = lrg_state_buffer_read_double (buffer);
	is.clutch = lrg_state_buffer_read_double (buffer);
	is.steer = lrg_state_buffer_read_double (buffer);
	is.hand_brake = lrg_state_buffer_read_double (buffer);
	is.ignition = lrg_state_buffer_read_boolean (buffer);
	is.starter = lrg_state_buffer_read_boolean (buffer);
	begun = lrg_state_buffer_read_boolean (buffer);
	there = lrg_state_buffer_read_boolean (buffer);
	has_body = lrg_state_buffer_read_boolean (buffer);
	if (has_body)
		_lrg_body_state_read (&body, buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version < STATE_VERSION || version > STATE_VERSION_MORE || there != ensure_vehicle (self) || !(is.throttle >= 0.0 && is.throttle <= 1.0) || !(is.brake >= 0.0 && is.brake <= 1.0) ||
	    !(is.clutch >= 0.0 && is.clutch <= 1.0) || !(is.steer >= -1.0 && is.steer <= 1.0) || !(is.hand_brake >= 0.0 && is.hand_brake <= 1.0) ||
	    (has_body && (!there || !_lrg_body_state_is_sane (&body) || !get_body (self, &now))))
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "This is not the state of this vehicle");
		return FALSE;
	}
	/* what was saved is a vehicle with its setup, or without one */
	if (there && has_other_setup (self, setup))
	{
		had = self->setup != NULL ? g_object_ref (self->setup) : NULL;
		before = lrg_state_buffer_new ();
		lrg_motor_vehicle_component_save_state (stateful, before);
		if (!load_other_setup (self, setup, error))
			return FALSE;
	}
	if (there && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->vehicle), buffer, error))
	{
		go_back (self, had, before);
		return FALSE;
	}
	self->people = people;
	self->unbelted = unbelted;
	if (!load_car (self, version >= STATE_VERSION_CAR, buffer, error))
	{
		go_back (self, had, before);
		return FALSE;
	}
	if (has_body)
	{
		LrgDynamicsWorld *physics = NULL;
		const guint       id = lrg_motor_vehicle_get_body (self->vehicle, &physics);

		_lrg_body_state_put (physics, id, &body);
	}
	self->controls = is;
	self->begun = begun;
	memcpy (self->doors.wants, doors.wants, sizeof doors.wants);
	memcpy (self->doors.is, doors.is, sizeof doors.is);
	/* what is simulated is said here and now, not by who saved it */
	self->asked_once = FALSE;
	return TRUE;
}

static void
lrg_motor_vehicle_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_motor_vehicle_component_get_state_id;
	iface->save_state = lrg_motor_vehicle_component_save_state;
	iface->load_state = lrg_motor_vehicle_component_load_state;
}

static const gchar *
lrg_motor_vehicle_component_get_save_id (LrgSaveable *saveable)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (saveable);
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "motor-vehicle";
	g_free (self->save_id);
	self->save_id = g_strconcat ("motor-vehicle-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_motor_vehicle_component_save (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (saveable);
	g_autoptr(GBytes)         bytes = NULL;
	g_autofree gchar         *text = NULL;
	gconstpointer             data;
	gsize                     size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_motor_vehicle_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "vehicle", text);
	return TRUE;
}

static gboolean
lrg_motor_vehicle_component_load (LrgSaveable     *saveable,
                                  LrgSaveContext  *context,
                                  GError         **error)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (saveable);
	const gchar              *text = lrg_save_context_read_string (context, "vehicle", NULL);
	guchar                   *data;
	gsize                     size;

	(void) error;
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	return TRUE;
}

static void
lrg_motor_vehicle_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_motor_vehicle_component_get_save_id;
	iface->save = lrg_motor_vehicle_component_save;
	iface->load = lrg_motor_vehicle_component_load;
}

/* =================================================================== * The class
 * ========================================================================== */

static gdouble
get_share (gdouble value)
{
	return value >= 0.0 ? MIN (value, 1.0) : 0.0;
}

LrgMotorVehicle *
lrg_motor_vehicle_component_get_vehicle (LrgMotorVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);

	return ensure_vehicle (self) ? self->vehicle : NULL;
}

LrgMotorVehicleDef *
lrg_motor_vehicle_component_get_def (LrgMotorVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);

	return ensure_vehicle (self) ? self->def : NULL;
}

GObject *
lrg_motor_vehicle_component_get_system (LrgMotorVehicleComponent *self,
                                        const gchar              *name)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	if (ensure_vehicle (self))
		ask_switches (self);
	return self->systems != NULL ? _lrg_car_systems_get (self->systems, name) : NULL;
}

void
lrg_motor_vehicle_component_get_switches (LrgMotorVehicleComponent *self,
                                          LrgCarSwitches           *out)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self));
	g_return_if_fail (out != NULL);

	*out = self->switches;
}

void
lrg_motor_vehicle_component_set_switches (LrgMotorVehicleComponent *self,
                                          const LrgCarSwitches     *switches)
{
	LrgCarSwitches next;
	guint          i;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self));
	g_return_if_fail (switches != NULL);

	/* member by member, so that there is nothing between them that differs */
	memset (&next, 0, sizeof next);
	next.lights = CLAMP (switches->lights, LRG_CAR_LIGHTS_OFF, LRG_CAR_LIGHTS_HIGH);
	next.indicator = CLAMP (switches->indicator, -1, 1);
	next.hazard = switches->hazard != FALSE;
	next.horn = switches->horn != FALSE;
	next.wipers = MIN (switches->wipers, 3);
	next.washer = switches->washer != FALSE;
	next.blower = get_share (switches->blower);
	next.warmth = get_share (switches->warmth);
	next.screen = get_share (switches->screen);
	next.recirculate = switches->recirculate != FALSE;
	next.cooler = switches->cooler != FALSE;
	next.rear_heater = switches->rear_heater != FALSE;
	for (i = 0; i < LRG_CAR_WINDOWS; i++)
		next.windows[i] = get_share (switches->windows[i]);
	self->switches = next;
}

gboolean
lrg_motor_vehicle_component_read_car (LrgMotorVehicleComponent *self,
                                      LrgCarReading            *out)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (!ensure_vehicle (self))
		return FALSE;
	if (self->systems != NULL)
		*out = self->reading;
	else
	{
		LrgCarCase          of;
		LrgMotorVehicleSpec spec;
		LrgMotorControls    controls;

		lay_out_case (self, &of, &spec, &controls, out);
		of.outside = self->air;
		_lrg_car_begin_reading (&of);
	}
	if (self->systems == NULL || _lrg_car_systems_get (self->systems, LRG_VEHICLE_SYSTEM_ELECTRIC) == NULL)
	{
		/* 90 times a minute, lit for a little more than half of it */
		const gboolean dark = fmod (self->blinking, 60.0 / 90.0) > 0.36;

		if (dark)
			out->lit[LRG_CAR_LOAD_LEFT] = out->lit[LRG_CAR_LOAD_RIGHT] = 0.0;
	}
	return TRUE;
}

void
lrg_motor_vehicle_component_set_def (LrgMotorVehicleComponent *self,
                                     LrgMotorVehicleDef       *def)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self));
	g_return_if_fail (def == NULL || LRG_IS_MOTOR_VEHICLE_DEF (def));

	if (def != NULL)
		g_object_ref (def);
	forget_vehicle (self);
	drop_looks (self);
	self->def = def;
	/* without one it is what its file says again */
}

LrgVehicleSetup *
lrg_motor_vehicle_component_get_setup (LrgMotorVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);

	return ensure_vehicle (self) ? self->setup : NULL;
}

gboolean
lrg_motor_vehicle_component_set_setup (LrgMotorVehicleComponent  *self,
                                       LrgVehicleSetup           *setup,
                                       GError                   **error)
{
	g_autoptr(LrgVehicleSetup) own = NULL;
	g_autofree gchar          *text = NULL;
	LrgVehicleSetupItem        item;
	guint                      i;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	g_return_val_if_fail (setup == NULL || LRG_IS_VEHICLE_SETUP (setup), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!ensure_vehicle (self))
	{
		g_set_error_literal (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE, "There is no vehicle to set up");
		return FALSE;
	}
	if (setup == NULL)
		return self->setup == NULL || put_setup (self, NULL, error);
	/* one of its own: nobody changes it from outside, and it fits the vehicle that is here */
	own = lrg_vehicle_setup_new (self->plain);
	lrg_vehicle_setup_set_name (own, lrg_vehicle_setup_get_name (setup));
	for (i = 0; lrg_vehicle_setup_get_item (setup, i, &item); i++)
		if (lrg_vehicle_setup_is_set (setup, item.name) &&
		    !lrg_vehicle_setup_set_value (own, item.name, lrg_vehicle_setup_get_value (setup, item.name), error))
			return FALSE;
	/* the same numbers need no other vehicle */
	text = lrg_vehicle_setup_get_n_set (own) > 0 ? lrg_vehicle_setup_write (own) : NULL;
	if (has_other_setup (self, text))
		return put_setup (self, own, error);
	g_set_object (&self->setup, own);
	return TRUE;
}

static void
lrg_motor_vehicle_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (object);
	LrgMotorReading           now;

	memset (&now, 0, sizeof now);
	if (prop_id >= PROP_SPEED && prop_id != PROP_SETUP_PATH && prop_id != PROP_CHAINS && ensure_vehicle (self))
		lrg_motor_vehicle_read (self->vehicle, &now);
	switch (prop_id)
	{
	case PROP_VEHICLE_PATH:
		g_value_set_string (value, self->path);
		break;
	case PROP_SETUP_PATH:
		g_value_set_string (value, self->setup_path);
		break;
	case PROP_CHAINS:
		g_value_set_enum (value, self->chains);
		break;
	case PROP_SYSTEMS:
		g_value_set_enum (value, self->preset);
		break;
	case PROP_AIDS:
		g_value_set_string (value, self->aids);
		break;
	case PROP_PEOPLE:
		g_value_take_string (value, write_seats (self->people));
		break;
	case PROP_UNBELTED:
		g_value_take_string (value, write_seats (self->unbelted));
		break;
	case PROP_INJURIES:
		g_value_set_boolean (value, self->injuries);
		break;
	case PROP_LUCK:
		g_value_set_uint (value, self->luck);
		break;
	case PROP_RUNNING:
		g_value_set_boolean (value, self->running);
		break;
	case PROP_MODE:
		g_value_set_enum (value, self->vehicle != NULL ? lrg_gearbox_get_mode (lrg_motor_vehicle_get_gearbox (self->vehicle)) : self->mode);
		break;
	case PROP_THROTTLE:
		g_value_set_float (value, (gfloat) self->controls.throttle);
		break;
	case PROP_BRAKE:
		g_value_set_float (value, (gfloat) self->controls.brake);
		break;
	case PROP_CLUTCH:
		g_value_set_float (value, (gfloat) self->controls.clutch);
		break;
	case PROP_STEER:
		g_value_set_float (value, (gfloat) self->controls.steer);
		break;
	case PROP_HAND_BRAKE:
		g_value_set_float (value, (gfloat) self->controls.hand_brake);
		break;
	case PROP_IGNITION:
		g_value_set_boolean (value, self->controls.ignition);
		break;
	case PROP_STARTER:
		g_value_set_boolean (value, self->controls.starter);
		break;
	case PROP_SPEED:
		g_value_set_float (value, (gfloat) now.speed);
		break;
	case PROP_RPM:
		g_value_set_float (value, (gfloat) now.rpm);
		break;
	case PROP_GEAR:
		g_value_set_int (value, now.gear);
		break;
	case PROP_FUEL:
		g_value_set_float (value, (gfloat) now.fuel);
		break;
	case PROP_CHARGE:
		g_value_set_float (value, (gfloat) now.charge);
		break;
	case PROP_TIRES_GIVE:
		g_value_set_boolean (value, self->tires_give);
		break;
	case PROP_FEELS_OTHERS:
		g_value_set_boolean (value, self->feels);
		break;
	case PROP_WHEEL_ANGLE:
		g_value_set_float (value, self->wheel_angle);
		break;
	case PROP_LIGHTS:
		g_value_set_enum (value, self->switches.lights);
		break;
	case PROP_INDICATOR:
		g_value_set_int (value, self->switches.indicator);
		break;
	case PROP_HAZARD:
		g_value_set_boolean (value, self->switches.hazard);
		break;
	case PROP_HORN:
		g_value_set_boolean (value, self->switches.horn);
		break;
	case PROP_WIPERS:
		g_value_set_uint (value, self->switches.wipers);
		break;
	case PROP_WASHER:
		g_value_set_boolean (value, self->switches.washer);
		break;
	case PROP_BLOWER:
		g_value_set_float (value, (gfloat) self->switches.blower);
		break;
	case PROP_WARMTH:
		g_value_set_float (value, (gfloat) self->switches.warmth);
		break;
	case PROP_SCREEN:
		g_value_set_float (value, (gfloat) self->switches.screen);
		break;
	case PROP_RECIRCULATE:
		g_value_set_boolean (value, self->switches.recirculate);
		break;
	case PROP_COOLER:
		g_value_set_boolean (value, self->switches.cooler);
		break;
	case PROP_REAR_HEATER:
		g_value_set_boolean (value, self->switches.rear_heater);
		break;
	case PROP_WINDOW_FL:
		g_value_set_float (value, (gfloat) self->switches.windows[0]);
		break;
	case PROP_WINDOW_FR:
		g_value_set_float (value, (gfloat) self->switches.windows[1]);
		break;
	case PROP_WINDOW_RL:
		g_value_set_float (value, (gfloat) self->switches.windows[2]);
		break;
	case PROP_WINDOW_RR:
		g_value_set_float (value, (gfloat) self->switches.windows[3]);
		break;
	case PROP_AIR_TEMPERATURE:
		g_value_set_float (value, (gfloat) (self->air.temperature));
		break;
	case PROP_AIR_HUMIDITY:
		g_value_set_float (value, (gfloat) (self->air.humidity));
		break;
	case PROP_RAIN:
		g_value_set_float (value, (gfloat) (self->air.rain * 3.6e+06));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_motor_vehicle_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (object);
	guint                     i;

	switch (prop_id)
	{
	case PROP_VEHICLE_PATH:
		if (g_strcmp0 (self->path, g_value_get_string (value)) == 0)
			return;
		g_free (self->path);
		self->path = g_value_dup_string (value);
		forget_vehicle (self);
		drop_looks (self);
		break;
	case PROP_SETUP_PATH:
		if (g_strcmp0 (self->setup_path, g_value_get_string (value)) == 0)
			return;
		g_free (self->setup_path);
		self->setup_path = g_value_dup_string (value);
		/* before there is a vehicle it is only remembered */
		if (self->vehicle != NULL)
			read_setup (self);
		break;
	case PROP_SYSTEMS:
		self->preset = g_value_get_enum (value);
		self->asked_once = FALSE;
		break;
	case PROP_AIDS:
		g_free (self->aids);
		self->aids = g_value_dup_string (value);
		give_aids (self);
		break;
	case PROP_PEOPLE:
		self->people = read_seats (g_value_get_string (value));
		break;
	case PROP_UNBELTED:
		self->unbelted = read_seats (g_value_get_string (value));
		break;
	case PROP_INJURIES:
		self->injuries = g_value_get_boolean (value);
		/* what was before is no news */
		memset (self->has_sat, 0, sizeof self->has_sat);
		break;
	case PROP_LUCK:
		self->luck = g_value_get_uint (value);
		break;
	case PROP_RUNNING:
		self->running = g_value_get_boolean (value);
		break;
	case PROP_FEELS_OTHERS:
		self->feels = g_value_get_boolean (value);
		if (self->vehicle != NULL)
			lrg_motor_vehicle_set_feels_others (self->vehicle, self->feels || self->pulls > 0);
		break;
	case PROP_CHAINS:
		self->chains = g_value_get_enum (value);
		give_chains (self);
		break;
	case PROP_TIRES_GIVE:
		self->tires_give = g_value_get_boolean (value);
		for (i = 0; i < WHEELS && !self->tires_give; i++)
			g_clear_pointer (&self->looks[i].flat, _lrg_tire_look_free);
		break;
	case PROP_MODE:
		self->mode = g_value_get_enum (value);
		if (self->vehicle != NULL)
			lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (self->vehicle), self->mode);
		break;
	case PROP_THROTTLE:
		self->controls.throttle = (gdouble) g_value_get_float (value);
		break;
	case PROP_BRAKE:
		self->controls.brake = (gdouble) g_value_get_float (value);
		break;
	case PROP_CLUTCH:
		self->controls.clutch = (gdouble) g_value_get_float (value);
		break;
	case PROP_STEER:
		self->controls.steer = (gdouble) g_value_get_float (value);
		break;
	case PROP_HAND_BRAKE:
		self->controls.hand_brake = (gdouble) g_value_get_float (value);
		break;
	case PROP_IGNITION:
		self->controls.ignition = g_value_get_boolean (value);
		break;
	case PROP_STARTER:
		self->controls.starter = g_value_get_boolean (value);
		break;
	case PROP_LIGHTS:
		self->switches.lights = g_value_get_enum (value);
		break;
	case PROP_INDICATOR:
		self->switches.indicator = g_value_get_int (value);
		break;
	case PROP_HAZARD:
		self->switches.hazard = g_value_get_boolean (value);
		break;
	case PROP_HORN:
		self->switches.horn = g_value_get_boolean (value);
		break;
	case PROP_WIPERS:
		self->switches.wipers = g_value_get_uint (value);
		break;
	case PROP_WASHER:
		self->switches.washer = g_value_get_boolean (value);
		break;
	case PROP_BLOWER:
		self->switches.blower = (gdouble) g_value_get_float (value);
		break;
	case PROP_WARMTH:
		self->switches.warmth = (gdouble) g_value_get_float (value);
		break;
	case PROP_SCREEN:
		self->switches.screen = (gdouble) g_value_get_float (value);
		break;
	case PROP_RECIRCULATE:
		self->switches.recirculate = g_value_get_boolean (value);
		break;
	case PROP_COOLER:
		self->switches.cooler = g_value_get_boolean (value);
		break;
	case PROP_REAR_HEATER:
		self->switches.rear_heater = g_value_get_boolean (value);
		break;
	case PROP_WINDOW_FL:
		self->switches.windows[0] = (gdouble) g_value_get_float (value);
		break;
	case PROP_WINDOW_FR:
		self->switches.windows[1] = (gdouble) g_value_get_float (value);
		break;
	case PROP_WINDOW_RL:
		self->switches.windows[2] = (gdouble) g_value_get_float (value);
		break;
	case PROP_WINDOW_RR:
		self->switches.windows[3] = (gdouble) g_value_get_float (value);
		break;
	case PROP_AIR_TEMPERATURE:
		self->air.temperature = (gdouble) g_value_get_float (value);
		self->aired = 0;
		break;
	case PROP_AIR_HUMIDITY:
		self->air.humidity = (gdouble) g_value_get_float (value);
		self->aired = 0;
		break;
	case PROP_RAIN:
		self->air.rain = (gdouble) g_value_get_float (value) / 3.6e+06;
		self->aired = 0;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_motor_vehicle_component_dispose (GObject *object)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (object);

	forget_vehicle (self);
	drop_looks (self);
	G_OBJECT_CLASS (lrg_motor_vehicle_component_parent_class)->dispose (object);
}

static void
lrg_motor_vehicle_component_finalize (GObject *object)
{
	LrgMotorVehicleComponent *self = LRG_MOTOR_VEHICLE_COMPONENT (object);

	g_free (self->path);
	g_free (self->aids);
	g_free (self->setup_path);
	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_bytes_unref);
	g_free (self->guide);
	G_OBJECT_CLASS (lrg_motor_vehicle_component_parent_class)->finalize (object);
}

static void
lrg_motor_vehicle_component_class_init (LrgMotorVehicleComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_motor_vehicle_component_dispose;
	object_class->finalize = lrg_motor_vehicle_component_finalize;
	object_class->get_property = lrg_motor_vehicle_component_get_property;
	object_class->set_property = lrg_motor_vehicle_component_set_property;
	component_class->world_entered = lrg_motor_vehicle_component_world_entered;
	component_class->world_exited = lrg_motor_vehicle_component_world_exited;
	component_class->collect_render = lrg_motor_vehicle_component_collect_render;

	/**
	 * LrgMotorVehicleComponent:vehicle-path:
	 *
	 * A *.vehicle.yaml, or the name of a vehicle that comes with the engine.
	 *
	 * Since: 0.46
	 */
	properties[PROP_VEHICLE_PATH] = g_param_spec_string ("vehicle-path", NULL, "A *.vehicle.yaml, or a name as hatchback", NULL, rw);
	/**
	 * LrgMotorVehicleComponent:setup-path:
	 *
	 * A *.setup.yaml with what is set otherwise than in the file of the vehicle, or the name
	 * of one in the folder of a vehicle that comes with the engine. Without it, and with one
	 * that cannot be read, the vehicle is as its file has it. Another one while it drives is
	 * put in at once.
	 *
	 * Since: 0.50
	 */
	properties[PROP_SETUP_PATH] = g_param_spec_string ("setup-path", NULL, "A *.setup.yaml with what is set otherwise", NULL, rw);
	/**
	 * LrgMotorVehicleComponent:chains:
	 *
	 * On which wheels snow chains lie. They hold on ice and snow, less on dry asphalt, and
	 * are drawn. A saved vehicle comes back with those that it had.
	 *
	 * Since: 0.50
	 */
	properties[PROP_CHAINS] = g_param_spec_enum ("chains", NULL, "On which wheels snow chains lie", LRG_TYPE_SNOW_CHAINS, LRG_SNOW_CHAINS_NONE, rw);
	/**
	 * LrgMotorVehicleComponent:systems:
	 *
	 * Which systems are simulated. Single ones are switched by an
	 * #LrgSubstancePartsComponent beside it.
	 *
	 * Since: 0.46
	 */
	properties[PROP_SYSTEMS] = g_param_spec_enum ("systems", NULL, "How much of it is simulated", LRG_TYPE_VEHICLE_PRESET, LRG_VEHICLE_PRESET_UNSAID, rw);
	/**
	 * LrgMotorVehicleComponent:aids:
	 *
	 * The aids that are on: any of `anti-lock`, `traction`, `stability`, `launch` and
	 * `steer-help`, or `all`, or `none`. Without it they are as its file says: all.
	 *
	 * Since: 0.46
	 */
	properties[PROP_AIDS] = g_param_spec_string ("aids", NULL, "Aids that are on: all, none, or a list; empty: as the vehicle has them", NULL, rw);
	/**
	 * LrgMotorVehicleComponent:people:
	 *
	 * Who is on the front seats: "driver", "passenger", both with a comma between them, or
	 * "none". For the system "occupants"; what is seen there is said by the persons.
	 *
	 * Since: 0.49
	 */
	properties[PROP_PEOPLE] = g_param_spec_string ("people", NULL, "Who is on the front seats: driver, passenger, or none", "driver", rw);
	/**
	 * LrgMotorVehicleComponent:unbelted:
	 *
	 * Who of them has no belt on, as in #LrgMotorVehicleComponent:people.
	 *
	 * Since: 0.49
	 */
	properties[PROP_UNBELTED] = g_param_spec_string ("unbelted", NULL, "Who has no belt on: driver, passenger, or none", "none", rw);
	/**
	 * LrgMotorVehicleComponent:injuries:
	 *
	 * Whether a crash hurts them, by the loads that the system "occupants" measures:
	 * #LrgMotorVehicleComponent::injured is told, and a #LrgWoundComponent of the person
	 * who sits there gets the wound.
	 *
	 * Since: 0.50.1
	 */
	properties[PROP_INJURIES] = g_param_spec_boolean ("injuries", NULL, "A crash hurts who sits in it", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:luck:
	 *
	 * Which luck they have in a crash, together with the name of the entity: the same number
	 * gives the same injuries from the same loads.
	 *
	 * Since: 0.50.1
	 */
	properties[PROP_LUCK] = g_param_spec_uint ("luck", NULL, "Which luck they have in a crash", 0, G_MAXUINT, 0, rw);
	/**
	 * LrgMotorVehicleComponent:running:
	 *
	 * Whether its engine runs when the level begins.
	 *
	 * Since: 0.46
	 */
	properties[PROP_RUNNING] = g_param_spec_boolean ("running", NULL, "The engine runs at the start", TRUE, rw);
	/**
	 * LrgMotorVehicleComponent:mode:
	 *
	 * Where the gear lever stands.
	 *
	 * Since: 0.46
	 */
	properties[PROP_MODE] = g_param_spec_enum ("mode", NULL, "Where the gear lever stands", LRG_TYPE_GEARBOX_MODE, LRG_GEARBOX_MODE_DRIVE, rw);
	/**
	 * LrgMotorVehicleComponent:throttle:
	 *
	 * The pedal, 0 to 1.
	 *
	 * Since: 0.46
	 */
	properties[PROP_THROTTLE] = g_param_spec_float ("throttle", NULL, "Throttle pedal", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:brake:
	 *
	 * The pedal, 0 to 1.
	 *
	 * Since: 0.46
	 */
	properties[PROP_BRAKE] = g_param_spec_float ("brake", NULL, "Brake pedal", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:clutch:
	 *
	 * The pedal, 0 to 1: 1 parts the engine from the wheels.
	 *
	 * Since: 0.46
	 */
	properties[PROP_CLUTCH] = g_param_spec_float ("clutch", NULL, "Clutch pedal", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:steer:
	 *
	 * The steering wheel, -1 at its left stop, 1 at its right one.
	 *
	 * Since: 0.46
	 */
	properties[PROP_STEER] = g_param_spec_float ("steer", NULL, "Steering wheel, -1 left to 1 right", -1.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:hand-brake:
	 *
	 * 0 to 1.
	 *
	 * Since: 0.46
	 */
	properties[PROP_HAND_BRAKE] = g_param_spec_float ("hand-brake", NULL, "Hand brake", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:ignition:
	 *
	 * Whether the engine may run.
	 *
	 * Since: 0.46
	 */
	properties[PROP_IGNITION] = g_param_spec_boolean ("ignition", NULL, "The engine may run", TRUE, rw);
	/**
	 * LrgMotorVehicleComponent:starter:
	 *
	 * Whether the starter turns the engine.
	 *
	 * Since: 0.46
	 */
	properties[PROP_STARTER] = g_param_spec_boolean ("starter", NULL, "The starter turns the engine", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:speed:
	 *
	 * m/s ahead.
	 *
	 * Since: 0.46
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "Goes ahead at (m/s)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgMotorVehicleComponent:rpm:
	 *
	 * Of the engine, turns a minute.
	 *
	 * Since: 0.46
	 */
	properties[PROP_RPM] = g_param_spec_float ("rpm", NULL, "Turns of the engine a minute", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgMotorVehicleComponent:gear:
	 *
	 * 0 neutral, 1 up, less than nothing: reverse.
	 *
	 * Since: 0.46
	 */
	properties[PROP_GEAR] = g_param_spec_int ("gear", NULL, "Gear it is in", -100, 100, 0, ro);
	/**
	 * LrgMotorVehicleComponent:fuel:
	 *
	 * Liters in the tank.
	 *
	 * Since: 0.46
	 */
	properties[PROP_FUEL] = g_param_spec_float ("fuel", NULL, "In the tank (l)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgMotorVehicleComponent:charge:
	 *
	 * Of the battery that drives an electric car or a hybrid, 0 to 1.
	 *
	 * Since: 0.46
	 */
	properties[PROP_CHARGE] = g_param_spec_float ("charge", NULL, "Battery that drives it", 0.0f, 1.0f, 0.0f, ro);
	/**
	 * LrgMotorVehicleComponent:wheel-angle:
	 *
	 * How far the steering wheel in the driver's hands is turned, in degrees, to the right
	 * when positive.
	 *
	 * Since: 0.46
	 */
	properties[PROP_WHEEL_ANGLE] = g_param_spec_float ("wheel-angle", NULL, "Turn of the steering wheel (degrees)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgMotorVehicleComponent:feels-others:
	 *
	 * Whether it counts within its small steps what other bodies do to it, see
	 * lrg_motor_vehicle_set_feels_others(): for a load that lies on it.  A `coupling3d`, a
	 * `tow-line3d` and a `vehicle-winch3d` have it so while they hang on it.
	 *
	 * Since: 0.49
	 */
	properties[PROP_FEELS_OTHERS] = g_param_spec_boolean ("feels-others", NULL, "Whether it counts what others do to it within its small steps", FALSE,
	                                                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgMotorVehicleComponent:tires-give:
	 *
	 * Whether tires are drawn flat where they stand and with a bulge above it, as far as
	 * load and pressure press them in.  Only to look at: what they do is the same without.
	 * They are the entities `tire-front-left` and so on in the wheels, each with its own mesh.
	 *
	 * Since: 0.47
	 */
	properties[PROP_TIRES_GIVE] = g_param_spec_boolean ("tires-give", NULL, "Whether tires are drawn pressed flat by the ground", TRUE,
	                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgMotorVehicleComponent:lights:
	 *
	 * What the light switch is turned to.
	 *
	 * Since: 0.48
	 */
	properties[PROP_LIGHTS] = g_param_spec_enum ("lights", NULL, "What the light switch is turned to", LRG_TYPE_CAR_LIGHTS, LRG_CAR_LIGHTS_OFF, rw);
	/**
	 * LrgMotorVehicleComponent:indicator:
	 *
	 * -1 blinks on the left, 1 on the right, 0 not.
	 *
	 * Since: 0.48
	 */
	properties[PROP_INDICATOR] = g_param_spec_int ("indicator", NULL, "-1 blinks on the left, 1 on the right, 0 not", -1, 1, 0, rw);
	/**
	 * LrgMotorVehicleComponent:hazard:
	 *
	 * Whether both sides blink.
	 *
	 * Since: 0.48
	 */
	properties[PROP_HAZARD] = g_param_spec_boolean ("hazard", NULL, "Whether both sides blink", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:horn:
	 *
	 * Whether the horn is pressed.
	 *
	 * Since: 0.48
	 */
	properties[PROP_HORN] = g_param_spec_boolean ("horn", NULL, "Whether the horn is pressed", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:wipers:
	 *
	 * 0 off, 1 now and then, 2 slow, 3 fast.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WIPERS] = g_param_spec_uint ("wipers", NULL, "0 off, 1 now and then, 2 slow, 3 fast", 0, 3, 0, rw);
	/**
	 * LrgMotorVehicleComponent:washer:
	 *
	 * Whether water goes on the windscreen.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WASHER] = g_param_spec_boolean ("washer", NULL, "Whether water goes on the windscreen", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:blower:
	 *
	 * 0 to 1: the fan of the heater.
	 *
	 * Since: 0.48
	 */
	properties[PROP_BLOWER] = g_param_spec_float ("blower", NULL, "0 to 1: the fan of the heater", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:warmth:
	 *
	 * 0 to 1: how much of its air goes through the heater.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WARMTH] = g_param_spec_float ("warmth", NULL, "0 to 1: how much of its air goes through the heater", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:screen:
	 *
	 * 0 to 1: how much of it blows on the windscreen; the rest into the cabin.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SCREEN] = g_param_spec_float ("screen", NULL, "0 to 1: how much of it blows on the windscreen; the rest into the cabin", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:recirculate:
	 *
	 * Whether the fan takes the air of the cabin instead of that outside.
	 *
	 * Since: 0.48
	 */
	properties[PROP_RECIRCULATE] = g_param_spec_boolean ("recirculate", NULL, "Whether the fan takes the air of the cabin instead of that outside", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:cooler:
	 *
	 * Whether the air conditioning is on.
	 *
	 * Since: 0.48
	 */
	properties[PROP_COOLER] = g_param_spec_boolean ("cooler", NULL, "Whether the air conditioning is on", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:rear-heater:
	 *
	 * Whether the wires in the rear window are on.
	 *
	 * Since: 0.48
	 */
	properties[PROP_REAR_HEATER] = g_param_spec_boolean ("rear-heater", NULL, "Whether the wires in the rear window are on", FALSE, rw);
	/**
	 * LrgMotorVehicleComponent:window-front-left:
	 *
	 * 0 to 1: how far it is open.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WINDOW_FL] = g_param_spec_float ("window-front-left", NULL, "0 to 1: how far it is open", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:window-front-right:
	 *
	 * 0 to 1: how far it is open.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WINDOW_FR] = g_param_spec_float ("window-front-right", NULL, "0 to 1: how far it is open", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:window-rear-left:
	 *
	 * 0 to 1: how far it is open.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WINDOW_RL] = g_param_spec_float ("window-rear-left", NULL, "0 to 1: how far it is open", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:window-rear-right:
	 *
	 * 0 to 1: how far it is open.
	 *
	 * Since: 0.48
	 */
	properties[PROP_WINDOW_RR] = g_param_spec_float ("window-rear-right", NULL, "0 to 1: how far it is open", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgMotorVehicleComponent:air-temperature:
	 *
	 * K of the air around it, where no `life3d` says it.
	 *
	 * Since: 0.48
	 */
	properties[PROP_AIR_TEMPERATURE] = g_param_spec_float ("air-temperature", NULL, "K of the air around it, where no life3d says it", 150.0f, 350.0f, 283.15f, rw);
	/**
	 * LrgMotorVehicleComponent:air-humidity:
	 *
	 * 0 to 1 of the air around it, where no `life3d` says it.
	 *
	 * Since: 0.48
	 */
	properties[PROP_AIR_HUMIDITY] = g_param_spec_float ("air-humidity", NULL, "0 to 1 of the air around it, where no life3d says it", 0.0f, 1.0f, 0.75f, rw);
	/**
	 * LrgMotorVehicleComponent:rain:
	 *
	 * mm an hour that falls on it, where no `life3d` says it.
	 *
	 * Since: 0.48
	 */
	properties[PROP_RAIN] = g_param_spec_float ("rain", NULL, "mm an hour that falls on it, where no life3d says it", 0.0f, 500.0f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgMotorVehicleComponent::broke:
	 * @self: the vehicle
	 * @name: what: a name as in lrg_motor_vehicle_component_list_faults(), also when the
	 *   system that it belongs to is off
	 *
	 * A crash has just broken this, or made it worse. The same name comes again while the
	 * frame gives. Doors and panes are among it: `body/door-left`.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_BROKE] = g_signal_new ("broke", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	/**
	 * LrgMotorVehicleComponent::injured:
	 * @self: the vehicle
	 * @seat: an #LrgOccupantSeat
	 * @what: "head", "neck", "chest" or "thigh"
	 *
	 * A crash has just hurt somebody in it, with #LrgMotorVehicleComponent:injuries.  Once
	 * for each until lrg_occupant_reset().  Head, neck and chest are serious (AIS 3), a
	 * thigh is broken (AIS 2).
	 *
	 * Since: 0.50.1
	 */
	signals[SIGNAL_INJURED] = g_signal_new ("injured", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_STRING);
}

static void
lrg_motor_vehicle_component_init (LrgMotorVehicleComponent *self)
{
	self->people = 1u << LRG_OCCUPANT_SEAT_DRIVER;
	self->running = TRUE;
	self->tires_give = TRUE;
	self->refused = LRG_PHYSICS_NO_BODY;
	self->controls.ignition = TRUE;
	lrg_conditions_init (&self->air);
	self->outside = self->air;
	self->mode = LRG_GEARBOX_MODE_DRIVE;
	/* so that levels and the editor know the names */
	(void) lrg_vehicle_system_list ();
}

LrgMotorVehicleComponent *
lrg_motor_vehicle_component_new (void)
{
	return g_object_new (LRG_TYPE_MOTOR_VEHICLE_COMPONENT, NULL);
}

/* =================================================================== * What it drives on
 * ========================================================================== */

static void
lrg_drive_surface_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgDriveSurfaceComponent *self = LRG_DRIVE_SURFACE_COMPONENT (object);

	switch (prop_id)
	{
	case SURFACE_PROP_FRICTION:
		g_value_set_float (value, self->friction);
		break;
	case SURFACE_PROP_FIRM:
		g_value_set_float (value, self->firm);
		break;
	case SURFACE_PROP_SLIDE_FRICTION:
		g_value_set_float (value, self->slide_friction);
		break;
	case SURFACE_PROP_WETNESS:
		g_value_set_float (value, self->wetness);
		break;
	case SURFACE_PROP_WATER:
		g_value_set_float (value, self->water);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_drive_surface_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgDriveSurfaceComponent *self = LRG_DRIVE_SURFACE_COMPONENT (object);

	switch (prop_id)
	{
	case SURFACE_PROP_FRICTION:
		self->friction = g_value_get_float (value);
		break;
	case SURFACE_PROP_FIRM:
		self->firm = g_value_get_float (value);
		break;
	case SURFACE_PROP_SLIDE_FRICTION:
		self->slide_friction = g_value_get_float (value);
		break;
	case SURFACE_PROP_WETNESS:
		self->wetness = g_value_get_float (value);
		break;
	case SURFACE_PROP_WATER:
		self->water = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_drive_surface_component_class_init (LrgDriveSurfaceComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_drive_surface_component_get_property;
	object_class->set_property = lrg_drive_surface_component_set_property;

	/**
	 * LrgDriveSurfaceComponent:friction:
	 *
	 * How it grips beside dry asphalt, which is 1.
	 *
	 * Since: 0.46
	 */
	surface_properties[SURFACE_PROP_FRICTION] = g_param_spec_float ("friction", NULL, "Grips, beside dry asphalt", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgDriveSurfaceComponent:firm:
	 *
	 * That it holds together although it grips little, as oil and paint do: tires leave
	 * marks on it and smoke. 0: that is judged by the friction. No force changes.
	 *
	 * Since: 0.46
	 */
	surface_properties[SURFACE_PROP_FIRM] = g_param_spec_float ("firm", NULL, "Holds together although it grips little", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgDriveSurfaceComponent:slide-friction:
	 *
	 * How much of that is left when a tire slides; 0: as the tire has it.
	 *
	 * Since: 0.46
	 */
	surface_properties[SURFACE_PROP_SLIDE_FRICTION] = g_param_spec_float ("slide-friction", NULL, "Of that when a tire slides; 0: as the tire has it", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgDriveSurfaceComponent:wetness:
	 *
	 * How much water stands on it.
	 *
	 * Since: 0.46
	 */
	surface_properties[SURFACE_PROP_WETNESS] = g_param_spec_float ("wetness", NULL, "Water on it", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgDriveSurfaceComponent:water:
	 *
	 * Metres of water that stand on it, 0.005 in a cloudburst. A wheel that is fast enough
	 * floats on what its tread cannot swallow: it steers, drives and brakes no more.
	 *
	 * Since: 0.50
	 */
	surface_properties[SURFACE_PROP_WATER] = g_param_spec_float ("water", NULL, "m of water that stand on it", 0.0f, 1.0f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_SURFACE_PROPS, surface_properties);
}

static void
lrg_drive_surface_component_init (LrgDriveSurfaceComponent *self)
{
	self->friction = 1.0f;
}

LrgDriveSurfaceComponent *
lrg_drive_surface_component_new (void)
{
	return g_object_new (LRG_TYPE_DRIVE_SURFACE_COMPONENT, NULL);
}

LrgCrumple *
lrg_motor_vehicle_component_get_crumple (LrgMotorVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);
	return self->systems != NULL ? _lrg_car_crumple_get_frame (_lrg_car_systems_get (self->systems, LRG_VEHICLE_SYSTEM_CRUMPLE)) : NULL;
}

gboolean
lrg_motor_vehicle_component_open_door (LrgMotorVehicleComponent *self,
                                       const gchar              *name,
                                       gdouble                   how_far)
{
	guint door;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	door = _lrg_car_door_find (name);
	if (door == LRG_CAR_DOOR_LAST || !(how_far >= 0.0 && how_far <= 1.0) || lrg_motor_vehicle_component_is_jammed (self, name))
		return FALSE;
	self->doors.wants[door] = how_far;
	return TRUE;
}

gdouble
lrg_motor_vehicle_component_get_door (LrgMotorVehicleComponent *self,
                                      const gchar              *name)
{
	guint door;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);

	door = _lrg_car_door_find (name);
	return door < LRG_CAR_DOOR_LAST ? self->doors.is[door] : 0.0;
}

gboolean
lrg_motor_vehicle_component_is_jammed (LrgMotorVehicleComponent *self,
                                       const gchar              *name)
{
	g_autofree gchar *fault = NULL;
	GObject          *frame;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	frame = get_frame (self);
	if (frame == NULL || _lrg_car_door_find (name) == LRG_CAR_DOOR_LAST)
		return FALSE;
	fault = g_strconcat ("body/", name, NULL);
	return _lrg_car_crumple_get_broken (frame, fault) >= 0.5;
}

gboolean
lrg_motor_vehicle_component_is_crashing (LrgMotorVehicleComponent *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	return self->systems != NULL && _lrg_car_crumple_is_crashing (_lrg_car_systems_get (self->systems, LRG_VEHICLE_SYSTEM_CRUMPLE));
}

LrgOccupant *
lrg_motor_vehicle_component_get_occupant (LrgMotorVehicleComponent *self,
                                          LrgOccupantSeat           seat)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);
	return self->systems != NULL ? _lrg_car_occupants_get (_lrg_car_systems_get (self->systems, LRG_VEHICLE_SYSTEM_OCCUPANTS), seat) : NULL;
}
