/* lrg-car-electrics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgWiring has all that carries current: it works out volts and amps, melts fuses and
 * warms wires.  What it does not know of is here: how the volts and the resistance of a
 * battery go by its charge, its age and the cold, what an alternator can give at some
 * speed, and what a starter makes of its current.  So battery, alternator and starter are
 * sources there, whose volts and ohms are said anew when they have changed.
 *
 * The parts are the same and in the same order for every car; what a car does not have is
 * switched off.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../electric/lrg-powered.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-car-electrics.h"

#define STATE_VERSION 1
#define N_LOADS       LRG_CAR_LOAD_LAST
#define N_BULBS       LRG_CAR_ELECTRICS_BULBS

#define MOST_STEP     0.1
#define RPM           (G_PI / 30.0)
#define MOST_VOLTS    40.0

/* Bulbs are tested at 13.2 or 13.5 V (UN R37): that is what a car has while it drives. */
#define MADE_FOR      13.5      /* V of 12 */
#define RESTS_AT      12.6      /* V of 12, a full battery that gives something */

/* A battery at rest: 11.9 V empty, 12.65 V full (Battery Council International). */
#define EMPTY         11.89
#define FULLER        0.76
/* EN 50342-1: at -18 C the amps on its label leave 7.5 V after ten seconds.  Warm, it
 * gives 2.5 times as much, see get_strength () */
#define COLD_OHMS     (5.1 * 0.40)
/* of what goes in, this comes out again; as for the battery of LrgCircuit, a guess */
#define CHARGES       0.9
/* ohms by which a battery holds against being charged, for each Ah, by what is missing.
 * So chosen that one of 60 Ah takes 25 A half full and 1.5 A when it is full, at 14.2 V: a
 * guess after charging curves */
#define HOLDS         2.3
#define HOLDS_NEAR    1.05
/* Peukert, by which it holds less the faster it is emptied: 1.1 to 1.3 for lead */
#define PEUKERT       1.2
#define LEAST_SHARE   2e-4      /* of its strength that is left when it is empty */
#define DEEP_CYCLES   80.0      /* until worn out, by emptying it all: 50 to 150 */
#define KG_BY_AH      0.27      /* of 12 V */
#define HEATS         900.0     /* J/(kg K), of lead, acid and water together: a guess */
#define COOLS         1.0e4     /* s until 63 % as warm as what is around it: a guess */

/* An alternator: nothing below 1000 turns a minute, half of its amps at 1800, all at
 * 6000 (ISO 8854 rates it there); it makes 55 % of what it takes into current (Bosch
 * Automotive Handbook: 50 to 65 %). */
#define CUTS_IN       1000.0
#define RATED_AT      6000.0
#define MAKES         0.55
#define CONVERTS      0.92      /* a converter from the battery that drives */
#define BELT_DRAG     0.3       /* N m at the crank: a guess */
#define ALTERNATOR_OHMS 0.008
#define BY_WARMTH     0.010     /* V/K of 12 V that the regulator holds less when warm */

/* what a starter makes of its watts, with its gears and brushes: a guess */
#define STARTER_MAKES 0.65
/* it runs free of the engine that has caught, at this share of its own speed */
#define RUNS_FREE     0.93
/* control units are made to bridge the dip of a starter (ISO 16750-2); below 5 V of 12 for
 * longer than 0.1 s they give up: a guess */
#define LEAST_VOLTS   5.0
#define BRIDGES       0.1

/* indicators: 60 to 120 times a minute (UN R6), twice as fast with a dead bulb */
#define BLINKS        1.5       /* times a second */
#define LIT_FOR       0.54

/* the wires of battery and starter, m and mm2 */
#define MAIN_LENGTH   1.0
#define MAIN_AREA     25.0
#define CONTACT       1e-3      /* ohm that LrgWiring gives a joint in each conductor */

/* what a load is like in every car */
typedef struct
{
	guint      bulbs;
	gdouble    watts;       /* all its bulbs, at 13.5 V */
	gdouble    led_watts;
	gdouble    fuse;        /* A */
	LrgCarLoad shares;      /* whose fuse it has */
	gdouble    length;      /* m of wire, there and back over the body as one */
	gdouble    area;        /* mm2 */
	gdouble    drowns;      /* water as high as this shorts it, 0 to 1; more: never.  A guess */
} Kind;

/* Watts: bulbs by UN R37 (W5W, H7, P21W); motors by the data sheets of common parts. */
static const Kind kinds[N_LOADS] = {
	[LRG_CAR_LOAD_STARTER]     = { 0, 0.0, 0.0, 0.0, LRG_CAR_LOAD_LAST, MAIN_LENGTH, MAIN_AREA, 2.0 },
	/* 4 of 5 W, with the lamps of dials and number plate */
	[LRG_CAR_LOAD_SIDE]        = { 4, 36.0, 10.0, 10.0, LRG_CAR_LOAD_SIDE, 4.0, 1.5, 0.75 },
	[LRG_CAR_LOAD_LOW]         = { 2, 110.0, 50.0, 15.0, LRG_CAR_LOAD_LOW, 2.0, 1.5, 0.65 },
	[LRG_CAR_LOAD_HIGH]        = { 2, 110.0, 60.0, 15.0, LRG_CAR_LOAD_HIGH, 2.0, 1.5, 0.65 },
	[LRG_CAR_LOAD_BRAKE]       = { 3, 63.0, 12.0, 15.0, LRG_CAR_LOAD_BRAKE, 5.0, 1.5, 0.80 },
	[LRG_CAR_LOAD_REVERSE]     = { 2, 42.0, 12.0, 15.0, LRG_CAR_LOAD_BRAKE, 5.0, 1.5, 0.80 },
	[LRG_CAR_LOAD_LEFT]        = { 2, 42.0, 12.0, 15.0, LRG_CAR_LOAD_LEFT, 5.0, 1.5, 0.70 },
	[LRG_CAR_LOAD_RIGHT]       = { 2, 42.0, 12.0, 15.0, LRG_CAR_LOAD_LEFT, 5.0, 1.5, 0.70 },
	[LRG_CAR_LOAD_HORN]        = { 0, 100.0, 0.0, 15.0, LRG_CAR_LOAD_HORN, 2.0, 1.5, 0.45 },
	[LRG_CAR_LOAD_WIPERS]      = { 0, 60.0, 0.0, 20.0, LRG_CAR_LOAD_WIPERS, 2.0, 2.5, 1.0 },
	[LRG_CAR_LOAD_WASHER]      = { 0, 40.0, 0.0, 20.0, LRG_CAR_LOAD_WIPERS, 2.5, 2.5, 0.60 },
	[LRG_CAR_LOAD_BLOWER]      = { 0, 250.0, 0.0, 30.0, LRG_CAR_LOAD_BLOWER, 2.0, 4.0, 1.0 },
	[LRG_CAR_LOAD_COOLING_FAN] = { 0, 300.0, 0.0, 40.0, LRG_CAR_LOAD_COOLING_FAN, 2.0, 6.0, 0.50 },
	[LRG_CAR_LOAD_REAR_HEATER] = { 0, 160.0, 0.0, 25.0, LRG_CAR_LOAD_REAR_HEATER, 5.0, 2.5, 2.0 },
	[LRG_CAR_LOAD_COMPRESSOR]  = { 0, 120.0, 0.0, 20.0, LRG_CAR_LOAD_COMPRESSOR, 2.0, 2.5, 2.0 },
	[LRG_CAR_LOAD_FUEL_PUMP]   = { 0, 80.0, 0.0, 20.0, LRG_CAR_LOAD_FUEL_PUMP, 5.0, 2.5, 0.90 }
};

/* an alternator hangs low; a guess */
#define ALTERNATOR_DROWNS 0.45

/* All that changes and is not in the wiring. */
typedef struct
{
	gdouble  charge;
	gdouble  worn;
	gdouble  kelvin;
	gdouble  demand[N_LOADS];
	gdouble  emf, ohms;                /* of the battery, as the wiring has them */
	gdouble  makes;                    /* V of the alternator, as the wiring has them */
	gdouble  takes[N_LOADS];           /* W of each motor, as the wiring has them */
	gdouble  jump_volts, jump_ohms;
	gdouble  starved;                  /* s that the ignition has had too little */
	gdouble  blink;                    /* 0 to 1 */
	gboolean filling;                  /* the last current went into the battery */
	gboolean belt_torn;
	gboolean alternator_dead;
	guint32  on;                       /* relays that are closed; and the two below */
} Now;

#define ON_STARTER    (1u << LRG_CAR_LOAD_STARTER)
#define ON_ALTERNATOR (1u << N_LOADS)

struct _LrgCarElectrics
{
	GObject               parent_instance;

	LrgCarElectricsSpec   spec;
	Now                   now;
	LrgCarElectricsOutput last;
	gdouble               light[N_LOADS][N_BULBS];
	gdouble               jump_amps;

	LrgWiring            *wiring;
	guint                 battery, main, alternator, donor, starter, standby, ignition;
	GError               *failed;      /* while it is built */
	guint                 fuse[N_LOADS], relay[N_LOADS], wire[N_LOADS], bulb[N_LOADS][N_BULBS];
};

static void lrg_car_electrics_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarElectrics, lrg_car_electrics, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_car_electrics_stateful_init))
G_DEFINE_QUARK (lrg-car-electrics-error-quark, lrg_car_electrics_error)

GType
lrg_car_electrics_fault_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CAR_ELECTRICS_FAULT_FUSE, "LRG_CAR_ELECTRICS_FAULT_FUSE", "fuse" },
			{ LRG_CAR_ELECTRICS_FAULT_CUT, "LRG_CAR_ELECTRICS_FAULT_CUT", "cut" },
			{ LRG_CAR_ELECTRICS_FAULT_SHORT, "LRG_CAR_ELECTRICS_FAULT_SHORT", "short" },
			{ LRG_CAR_ELECTRICS_FAULT_BULB, "LRG_CAR_ELECTRICS_FAULT_BULB", "bulb" },
			{ LRG_CAR_ELECTRICS_FAULT_BELT, "LRG_CAR_ELECTRICS_FAULT_BELT", "belt" },
			{ LRG_CAR_ELECTRICS_FAULT_ALTERNATOR, "LRG_CAR_ELECTRICS_FAULT_ALTERNATOR", "alternator" },
			{ LRG_CAR_ELECTRICS_FAULT_FLAT, "LRG_CAR_ELECTRICS_FAULT_FLAT", "flat" },
			{ LRG_CAR_ELECTRICS_FAULT_OLD, "LRG_CAR_ELECTRICS_FAULT_OLD", "old" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgCarElectricsFault"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * What there is
 * ========================================================================== */

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return value >= least && value <= most;
}

static gdouble
get_share (gdouble value)
{
	return value > 0.0 ? MIN (value, 1.0) : 0.0;
}

static gboolean
is_led (const LrgCarElectricsSpec *spec,
        guint                      load)
{
	return kinds[load].bulbs > 0 && (spec->led & (1u << load)) != 0;
}

void
lrg_car_electrics_spec_init (LrgCarElectricsSpec *spec,
                             gdouble              volts,
                             gdouble              litres,
                             gboolean             diesel)
{
	const gboolean truck = volts > 18.0;
	guint          i;

	g_return_if_fail (spec != NULL);

	litres = is_from (litres, 0.01, 1000.0) ? litres : 1.5;
	memset (spec, 0, sizeof *spec);
	spec->volts = truck ? 24.0 : 12.0;
	/* what makers put in, as a line through common cars and trucks: a guess */
	spec->capacity = truck ? CLAMP (14.0 * litres, 100.0, 230.0) : CLAMP (30.0 + (diesel ? 20.0 : 15.0) * litres, 35.0, 110.0);
	spec->cold_amps = (truck ? 5.5 : 9.0) * spec->capacity;
	spec->charge = 1.0;
	spec->alternator = truck ? 100.0 : CLAMP (80.0 + 20.0 * litres, 80.0, 180.0);
	spec->alternator_ratio = truck ? 3.5 : 2.7;
	spec->regulator = truck ? 28.4 : 14.2;
	/* four times what a warm engine needs to be turned: some 20 N m for each litre */
	spec->starter_torque = (truck ? 80.0 : diesel ? 90.0 : 65.0) * litres;
	spec->starter_rpm = truck ? 220.0 : 300.0;
	for (i = 0; i < N_LOADS; i++)
	{
		spec->watts[i] = kinds[i].watts;
		spec->fuses[i] = kinds[i].fuse;
	}
	spec->ignition = 60.0;
	spec->standby = 0.02;
}

/* Which number is wrong, or NULL. */
static const gchar *
find_wrong (const LrgCarElectricsSpec *spec)
{
	guint i;

	if (spec->volts != 12.0 && spec->volts != 24.0)
		return "volts";
	if (!is_from (spec->capacity, 1.0, 5000.0))
		return "capacity";
	if (!is_from (spec->cold_amps, 1.0, 20000.0))
		return "cold_amps";
	if (!is_from (spec->charge, 0.0, 1.0))
		return "charge";
	if (!is_from (spec->worn, 0.0, 1.0))
		return "worn";
	if (!is_from (spec->alternator, 0.0, 2000.0))
		return "alternator";
	if (!is_from (spec->alternator_ratio, 0.1, 20.0))
		return "alternator_ratio";
	if (!is_from (spec->regulator, spec->volts, 1.4 * spec->volts))
		return "regulator";
	if (!is_from (spec->starter_torque, 0.0, 1e6))
		return "starter_torque";
	if (!is_from (spec->starter_rpm, 1.0, 1e4))
		return "starter_rpm";
	if (!is_from (spec->ignition, 0.0, 5000.0))
		return "ignition";
	if (!is_from (spec->standby, 0.0, 100.0))
		return "standby";
	for (i = 0; i < N_LOADS; i++)
	{
		/* a lamp of nothing is none, and one of a thousandth of a watt no filament */
		if (!is_from (spec->watts[i], 0.0, 1e4) || (spec->watts[i] > 0.0 && spec->watts[i] < 0.01))
			return "watts";
		if (i != LRG_CAR_LOAD_STARTER && !is_from (spec->fuses[i], 0.5, 1000.0))
			return "fuses";
	}
	if ((spec->led >> N_LOADS) != 0)
		return "led";
	return NULL;
}

gboolean
lrg_car_electrics_spec_check (const LrgCarElectricsSpec  *spec,
                              GError                    **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_VALUE, "The electrics of a car cannot have such %s", wrong);
	return FALSE;
}

guint
lrg_car_electrics_count_bulbs (LrgCarLoad load)
{
	return (guint) load < N_LOADS ? kinds[load].bulbs : 0;
}

LrgCarLoad
lrg_car_electrics_get_fuse (LrgCarLoad load)
{
	return (guint) load < N_LOADS ? kinds[load].shares : LRG_CAR_LOAD_LAST;
}

/* ==========================================================================
 * Laws
 * ========================================================================== */

/* the last of @at is more than any value */
static gdouble
follow (const gdouble (*at)[2],
        guint           n,
        gdouble         value)
{
	guint i;

	for (i = 1; i < n - 1 && value > at[i][0]; i++)
		;
	return at[i - 1][1] + (at[i][1] - at[i - 1][1]) * (value - at[i - 1][0]) / (at[i][0] - at[i - 1][0]);
}

/* How much of its amps a battery gives in the cold: 100 % at 80 F, 65 % at 32 F, 40 % at
 * 0 F, the table of the Battery Council International. */
static gdouble
get_strength (gdouble kelvin)
{
	static const gdouble table[][2] = { { -17.8, 0.40 }, { 0.0, 0.65 }, { 26.7, 1.0 }, { 60.0, 1.10 } };

	return CLAMP (follow (table, G_N_ELEMENTS (table), kelvin - 273.15), 0.05, 1.1);
}

/* How much of its Ah is to be had: IEEE Std 485, table of cell size correction factors. */
static gdouble
get_holding (gdouble kelvin)
{
	static const gdouble table[][2] = {
		{ -3.9, 1.0 / 1.520 }, { 4.4, 1.0 / 1.300 }, { 10.0, 1.0 / 1.190 }, { 15.6, 1.0 / 1.110 }, { 25.0, 1.0 }, { 37.8, 1.0 / 0.910 }
	};

	return CLAMP (follow (table, G_N_ELEMENTS (table), kelvin - 273.15), 0.1, 1.1);
}

/* Batteries of 12 V in a row. */
static inline gdouble
get_twelves (const LrgCarElectricsSpec *spec)
{
	return spec->volts / 12.0;
}

static gdouble
get_emf (LrgCarElectrics *self)
{
	return get_twelves (&self->spec) * (EMPTY + FULLER * self->now.charge);
}

static gdouble
get_ohms (LrgCarElectrics *self,
          gboolean         filling)
{
	const LrgCarElectricsSpec *spec = &self->spec;
	const Now                 *now = &self->now;
	gdouble                    ohms = COLD_OHMS * get_twelves (spec) / spec->cold_amps;

	ohms /= get_strength (now->kelvin) * (0.2 + 0.8 * now->charge) * (1.0 - 0.85 * now->worn);
	if (filling)
		return ohms + HOLDS * get_twelves (spec) / (spec->capacity * (HOLDS_NEAR - now->charge));
	/* the last tenth is soon gone */
	return ohms / CLAMP (now->charge / 0.1, LEAST_SHARE, 1.0);
}

/* A that the alternator gives at most, at @rpm of the engine. */
static gdouble
get_most_amps (const LrgCarElectricsSpec *spec,
               gdouble                    rpm)
{
	const gdouble fast = (rpm * spec->alternator_ratio - CUTS_IN) / (RATED_AT - CUTS_IN);

	return fast > 0.0 ? spec->alternator * MIN (1.25 * fast / (fast + 0.25), 1.1) : 0.0;
}

/* A of the starter at the crank that stands: its power at the crank is torque by speed. */
static gdouble
get_stall_amps (const LrgCarElectricsSpec *spec)
{
	return MAX (spec->starter_torque * spec->starter_rpm * RPM / (STARTER_MAKES * RESTS_AT * get_twelves (spec)), 1.0);
}

/* ohm of all that is between a new battery and the winding of the starter */
static gdouble
get_way_ohms (const LrgCarElectricsSpec *spec)
{
	const gdouble copper = 0.0175 * 2.0 * 2.0 * MAIN_LENGTH / (MAIN_AREA * get_twelves (spec));

	return COLD_OHMS * get_twelves (spec) / spec->cold_amps + copper + 6.0 * CONTACT;
}

static gdouble
get_winding_ohms (const LrgCarElectricsSpec *spec)
{
	const gdouble all = RESTS_AT * get_twelves (spec) / get_stall_amps (spec);

	return MAX (all - get_way_ohms (spec), 0.15 * all);
}

/* ==========================================================================
 * Its wiring
 * ========================================================================== */

static const gchar *
get_nick (guint load)
{
	static const gchar *nicks[N_LOADS];
	static gsize        done = 0;

	if (g_once_init_enter (&done))
	{
		g_autoptr(GTypeClass) type = g_type_class_ref (LRG_TYPE_CAR_LOAD);
		guint                 i;

		for (i = 0; i < N_LOADS; i++)
			nicks[i] = g_enum_get_value (G_ENUM_CLASS (type), (gint) i)->value_nick;
		g_once_init_leave (&done, 1);
	}
	return nicks[load];
}

static guint
add (LrgCarElectrics     *self,
     const gchar         *name,
     const LrgWiringPart *part)
{
	/* the numbers have been checked, but copper and PVC are materials of a file */
	return self->failed == NULL ? lrg_wiring_add (self->wiring, name, part, &self->failed) : 0;
}

/* A source whose volts and ohms are said later. */
static guint
add_source (LrgCarElectrics *self,
            const gchar     *name,
            const gchar     *from,
            LrgWiringKind    kind,
            gdouble          ohms)
{
	LrgWiringPart part;

	lrg_wiring_part_init (&part, kind);
	part.from = from;
	part.volts = 0.0;
	part.ohms = ohms;
	part.hertz = 0.0;
	part.earthed = from == NULL;
	part.open = from != NULL;
	return add (self, name, &part);
}

static guint
add_wire (LrgCarElectrics *self,
          const gchar     *name,
          const gchar     *from,
          gdouble          length,
          gdouble          area)
{
	LrgWiringPart part;

	lrg_wiring_part_init (&part, LRG_WIRING_KIND_CABLE);
	part.from = from;
	part.length = length;
	part.area = area;
	part.cores = 2;
	return add (self, name, &part);
}

static guint
add_load (LrgCarElectrics *self,
          const gchar     *name,
          const gchar     *from,
          LrgWiringKind    kind,
          gdouble          watts)
{
	LrgWiringPart part;

	lrg_wiring_part_init (&part, kind);
	part.from = from;
	part.volts = MADE_FOR * get_twelves (&self->spec);
	part.hertz = 0.0;
	/* a filament has to have some, and hangs loose then */
	part.watts = watts > 0.0 || kind == LRG_WIRING_KIND_HEATER ? watts : 1.0;
	part.open = !(watts > 0.0);
	return add (self, name, &part);
}

static void
build (LrgCarElectrics *self)
{
	const LrgCarElectricsSpec *spec = &self->spec;
	const gdouble              thick = get_twelves (spec);
	guint                      i, k;

	self->battery = add_source (self, "battery", NULL, LRG_WIRING_KIND_SOURCE, 0.01);
	self->main = add_wire (self, "main", "battery", MAIN_LENGTH, MAIN_AREA * thick);
	self->alternator = add_source (self, "alternator", "main", LRG_WIRING_KIND_SOURCE, ALTERNATOR_OHMS * thick);
	self->donor = add_source (self, "jump", "main", LRG_WIRING_KIND_SOURCE, 0.01);
	self->standby = add_load (self, "standby", "main", LRG_WIRING_KIND_HEATER, spec->standby * MADE_FOR * thick);
	self->wire[LRG_CAR_LOAD_STARTER] = add_wire (self, "wire-starter", "main", MAIN_LENGTH, MAIN_AREA * thick);
	self->starter = add_source (self, "starter", "wire-starter", LRG_WIRING_KIND_MOTOR, get_winding_ohms (spec));

	for (i = LRG_CAR_LOAD_STARTER + 1; i < N_LOADS; i++)
	{
		const Kind       *is = &kinds[i];
		const gchar      *nick = get_nick (i);
		g_autofree gchar *fuse = g_strconcat ("fuse-", get_nick (is->shares), NULL);
		g_autofree gchar *relay = g_strconcat ("relay-", nick, NULL);
		g_autofree gchar *wire = g_strconcat ("wire-", nick, NULL);
		LrgWiringPart     part;

		if (is->shares == (LrgCarLoad) i)
		{
			lrg_wiring_part_init (&part, LRG_WIRING_KIND_FUSE);
			part.from = "main";
			part.amps = spec->fuses[i];
			self->fuse[i] = add (self, fuse, &part);
		}
		lrg_wiring_part_init (&part, LRG_WIRING_KIND_SWITCH);
		part.from = fuse;
		part.open = TRUE;
		self->relay[i] = add (self, relay, &part);
		self->wire[i] = add_wire (self, wire, relay, is->length, is->area);
		for (k = 0; k < is->bulbs; k++)
		{
			g_autofree gchar *name = g_strdup_printf ("%s-%u", nick, k);

			self->bulb[i][k] = add_load (self, name, wire, is_led (spec, i) ? LRG_WIRING_KIND_LOAD : LRG_WIRING_KIND_LAMP,
			                             spec->watts[i] / is->bulbs);
		}
		if (is->bulbs == 0)
			self->bulb[i][0] = add_load (self, nick, wire, LRG_WIRING_KIND_HEATER, spec->watts[i]);
	}
	self->ignition = add_load (self, "ignition", "wire-fuel-pump", LRG_WIRING_KIND_HEATER, spec->ignition);
}

/* The fuse that @load hangs on, 0 for the starter. */
static guint
get_fuse_part (LrgCarElectrics *self,
               guint            load)
{
	return load != LRG_CAR_LOAD_STARTER ? self->fuse[kinds[load].shares] : 0;
}

/* Says the volts and ohms of the battery when they have changed by more than nobody sees:
 * an installation where nothing changes costs next to nothing. */
static void
tell_battery (LrgCarElectrics *self)
{
	Now          *now = &self->now;
	const gdouble emf = get_emf (self);
	const gdouble ohms = get_ohms (self, now->filling);

	if (!(fabs (emf - now->emf) < 1e-3))
	{
		(void) lrg_wiring_set_volts (self->wiring, self->battery, emf);
		now->emf = emf;
	}
	if (!(fabs (ohms - now->ohms) < 0.01 * now->ohms))
	{
		(void) lrg_wiring_set_ohms (self->wiring, self->battery, ohms);
		now->ohms = ohms;
	}
}

static void
set_on (LrgCarElectrics *self,
        guint32          bit,
        guint            part,
        gboolean         on)
{
	if (((self->now.on & bit) != 0) == (on != FALSE))
		return;
	(void) lrg_wiring_set_closed (self->wiring, part, on);
	self->now.on = on ? self->now.on | bit : self->now.on & ~bit;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* Whether a side blinks faster since one of its bulbs is dead: a relay that feels the
 * current.  Diodes have one that does not. */
static gboolean
has_dead_bulb (LrgCarElectrics *self,
               guint            load)
{
	guint i;

	if (is_led (&self->spec, load) || self->spec.watts[load] <= 0.0)
		return FALSE;
	for (i = 0; i < kinds[load].bulbs; i++)
	{
		LrgWiringReading is;

		(void) lrg_wiring_read (self->wiring, self->bulb[load][i], &is);
		if (!is.closed)
			return TRUE;
	}
	return FALSE;
}

static void
switch_loads (LrgCarElectrics            *self,
              const LrgCarElectricsInput *in,
              gdouble                     seconds)
{
	Now     *now = &self->now;
	gdouble  want[N_LOADS];
	gboolean blinks;
	guint    i;

	for (i = 0; i < N_LOADS; i++)
		want[i] = MAX (get_share (in->want[i]), now->demand[i]);

	/* it begins lit */
	blinks = want[LRG_CAR_LOAD_LEFT] > 0.0 || want[LRG_CAR_LOAD_RIGHT] > 0.0;
	if (blinks)
	{
		const gboolean hurries = (want[LRG_CAR_LOAD_LEFT] > 0.0 && has_dead_bulb (self, LRG_CAR_LOAD_LEFT)) ||
		                         (want[LRG_CAR_LOAD_RIGHT] > 0.0 && has_dead_bulb (self, LRG_CAR_LOAD_RIGHT));

		if (now->blink >= LIT_FOR)
			want[LRG_CAR_LOAD_LEFT] = want[LRG_CAR_LOAD_RIGHT] = 0.0;
		now->blink += seconds * (hurries ? 2.0 * BLINKS : BLINKS);
		now->blink -= floor (now->blink);
	}
	else
		now->blink = 0.0;

	for (i = LRG_CAR_LOAD_STARTER + 1; i < N_LOADS; i++)
	{
		/* the engine's own electrics hang on the wire of its pump */
		const gboolean on = i == LRG_CAR_LOAD_FUEL_PUMP ? in->ignition != FALSE : want[i] > 0.0 && self->spec.watts[i] > 0.0;

		set_on (self, 1u << i, self->relay[i], on);
		if (on && kinds[i].bulbs == 0)
		{
			/* a slower speed is behind a resistor, or comes in pulses */
			const gdouble watts = self->spec.watts[i] * want[i];

			if (watts != now->takes[i])
			{
				(void) lrg_wiring_set_watts (self->wiring, self->bulb[i][0], watts);
				now->takes[i] = watts;
			}
		}
	}
	set_on (self, ON_STARTER, self->starter, want[LRG_CAR_LOAD_STARTER] > 0.0 && self->spec.starter_torque > 0.0);
}

/* The regulator: as many volts as it takes to hold those behind the battery, and no more
 * amps than there are.  What is behind it is known as one source with one resistance. */
static void
run_alternator (LrgCarElectrics            *self,
                const LrgCarElectricsInput *in,
                gdouble                     rpm)
{
	const LrgCarElectricsSpec *spec = &self->spec;
	Now                       *now = &self->now;
	const gdouble              twelves = get_twelves (spec);
	gdouble                    most, volts, ohms, holds, amps, makes;

	if (now->alternator_dead || !in->ignition)
		most = 0.0;
	else if (spec->converter)
		most = in->drive_charge > 0.02 ? spec->alternator : 0.0;
	else
		most = now->belt_torn || in->belt_gone ? 0.0 : get_most_amps (spec, rpm);
	set_on (self, ON_ALTERNATOR, self->alternator, most > 0.0);
	if (!(most > 0.0))
		return;

	holds = spec->regulator - twelves * CLAMP (BY_WARMTH * (now->kelvin - 298.15), -0.6, 0.6);
	if (!lrg_wiring_get_supply (self->wiring, self->alternator, &volts, &ohms) || !isfinite (ohms) || !isfinite (volts))
	{
		volts = holds;
		ohms = 1.0;
	}
	ohms += ALTERNATOR_OHMS * twelves;
	amps = CLAMP ((holds - volts) / ohms, 0.0, most);
	makes = amps <= 0.0 ? volts : amps < most ? holds : volts + amps * ohms;
	if (!(fabs (makes - now->makes) < 5e-4))
	{
		(void) lrg_wiring_set_volts (self->wiring, self->alternator, makes);
		now->makes = makes;
	}
}

/* The share of its light that a bulb gives. */
static gdouble
look_at_bulb (LrgCarElectrics *self,
              guint            load,
              guint            which)
{
	const gdouble    made_for = MADE_FOR * get_twelves (&self->spec);
	LrgWiringReading is;
	LrgPower         power;

	(void) lrg_wiring_read (self->wiring, self->bulb[load][which], &is);
	if (is_led (&self->spec, load))
		/* its driver keeps the current until it drops out: made for 9 to 16 V */
		return is.closed ? get_share ((is.volts / made_for - 0.55) / 0.10) : 0.0;
	/* under this one sees nothing of it */
	if (is.kelvin < 900.0)
		return 0.0;
	lrg_power_init (&power, is.volts / made_for, is.watts, self->spec.watts[load] / kinds[load].bulbs, is.kelvin);
	return power.light < 1e-4 ? 0.0 : MIN (power.light, 1.0);
}

static void
look_at_loads (LrgCarElectrics       *self,
               LrgCarElectricsOutput *out)
{
	const gdouble made_for = MADE_FOR * get_twelves (&self->spec);
	guint         i, k;

	for (i = LRG_CAR_LOAD_STARTER + 1; i < N_LOADS; i++)
	{
		LrgWiringReading is;
		gdouble          share;

		if (self->spec.watts[i] <= 0.0)
			continue;
		if (kinds[i].bulbs > 0)
		{
			for (k = 0; k < kinds[i].bulbs; k++)
			{
				self->light[i][k] = look_at_bulb (self, i, k);
				out->lit[i] += self->light[i][k] / kinds[i].bulbs;
			}
			continue;
		}
		if ((self->now.on & (1u << i)) == 0)
			continue;
		(void) lrg_wiring_read (self->wiring, self->bulb[i][0], &is);
		share = get_share (is.volts / made_for);
		if (i == LRG_CAR_LOAD_REAR_HEATER)
			share *= share;
		else if (i == LRG_CAR_LOAD_HORN)
			/* its membrane does not come loose below some 7 V: a guess */
			share = get_share ((share - 0.5) / 0.45);
		else if (share < 0.25)
			/* a motor turns by its volts, until its brushes hold it */
			share = 0.0;
		out->lit[i] = share * self->now.takes[i] / self->spec.watts[i];
	}
}

static void
run_battery (LrgCarElectrics *self,
             gdouble          amps,
             gdouble          ambient,
             gdouble          seconds)
{
	const LrgCarElectricsSpec *spec = &self->spec;
	Now                       *now = &self->now;
	const gdouble              holds = spec->capacity * get_holding (now->kelvin) * (1.0 - 0.8 * now->worn);
	const gdouble              usual = spec->capacity / 20.0;
	gdouble                    moves = fabs (amps) * seconds / (3600.0 * holds);

	/* @amps are out of it */
	if (amps > 0.0)
	{
		if (amps > usual)
			moves *= lrg_det_pow (amps / usual, PEUKERT - 1.0);
		moves = MIN (moves, now->charge);
		if (now->charge < 0.5)
			now->worn = MIN (now->worn + 2.0 * moves / DEEP_CYCLES, 1.0);
		now->charge -= moves;
	}
	else
		now->charge = MIN (now->charge + CHARGES * moves, 1.0);
	now->filling = amps < 0.0;
	now->kelvin += (ambient - now->kelvin) * seconds / (COOLS + seconds) +
	               MIN (amps * amps * get_ohms (self, FALSE), 5000.0) * seconds / (HEATS * KG_BY_AH * spec->capacity * get_twelves (spec));
	now->kelvin = CLAMP (now->kelvin, 150.0, 400.0);
}

void
lrg_car_electrics_step (LrgCarElectrics            *self,
                        const LrgCarElectricsInput *in,
                        gdouble                     seconds,
                        LrgCarElectricsOutput      *out)
{
	const LrgCarElectricsSpec *spec;
	Now                       *now;
	LrgCarElectricsOutput      is;
	LrgWiringReading           part;
	gdouble                    twelves, rpm, turns, ambient;

	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));
	g_return_if_fail (in != NULL);

	spec = &self->spec;
	now = &self->now;
	twelves = get_twelves (spec);
	seconds = seconds > 0.0 ? MIN (seconds, MOST_STEP) : 0.0;
	rpm = in->rpm > 0.0 ? MIN (in->rpm, 1e5) : 0.0;
	ambient = is_from (in->temperature, 150.0, 400.0) ? in->temperature : now->kelvin;
	turns = MIN (rpm / spec->starter_rpm, RUNS_FREE);
	memset (&is, 0, sizeof is);

	tell_battery (self);
	switch_loads (self, in, seconds);
	if ((now->on & ON_STARTER) != 0)
		/* what it makes against the battery by turning */
		(void) lrg_wiring_set_volts (self->wiring, self->starter, RESTS_AT * twelves * turns);
	run_alternator (self, in, rpm);
	lrg_wiring_step (self->wiring, seconds);

	(void) lrg_wiring_read (self->wiring, self->standby, &part);
	is.volts = part.volts;
	(void) lrg_wiring_read (self->wiring, self->battery, &part);
	is.amps = -part.amps;
	run_battery (self, part.amps, ambient, seconds);
	is.battery = now->charge;
	is.battery_temperature = now->kelvin;
	look_at_loads (self, &is);

	if ((now->on & ON_STARTER) != 0)
	{
		(void) lrg_wiring_read (self->wiring, self->starter, &part);
		is.starter_amps = fabs (part.amps);
		/* the torque that these amps make is that of its line at this speed */
		is.starter = is.starter_amps > 0.0 ? MIN (turns + is.starter_amps / get_stall_amps (spec), 1.0) : 0.0;
		is.lit[LRG_CAR_LOAD_STARTER] = is.starter;
	}
	if ((now->on & ON_ALTERNATOR) != 0)
	{
		(void) lrg_wiring_read (self->wiring, self->alternator, &part);
		is.alternator = MAX (part.amps, 0.0);
		is.alternator_watts = is.alternator * MAX (part.volts, 0.0) / (spec->converter ? CONVERTS : MAKES);
	}
	if (!spec->converter && spec->alternator > 0.0 && !now->belt_torn && !in->belt_gone && rpm > 0.0)
		is.torque = BELT_DRAG + is.alternator_watts / MAX (rpm * RPM, 10.0);
	self->jump_amps = 0.0;
	if (now->jump_volts > 0.0)
	{
		(void) lrg_wiring_read (self->wiring, self->donor, &part);
		self->jump_amps = part.amps;
	}

	is.sparks = TRUE;
	if (in->ignition)
	{
		(void) lrg_wiring_read (self->wiring, self->ignition, &part);
		now->starved = part.volts < LEAST_VOLTS * twelves ? MIN (now->starved + seconds, 1.0) : 0.0;
		is.sparks = now->starved < BRIDGES;
	}
	else
		now->starved = 0.0;
	is.charging = is.amps > 0.0;
	is.warning = in->ignition && (is.alternator < 0.01 || is.volts < 11.8 * twelves);
	self->last = is;
	if (out != NULL)
		*out = is;
}

void
lrg_car_electrics_read (LrgCarElectrics       *self,
                        LrgCarElectricsOutput *out)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));
	g_return_if_fail (out != NULL);

	*out = self->last;
}

gdouble
lrg_car_electrics_get_bulb (LrgCarElectrics *self,
                            LrgCarLoad       load,
                            guint            bulb)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), 0.0);

	return bulb < lrg_car_electrics_count_bulbs (load) ? self->light[load][bulb] : 0.0;
}

gdouble
lrg_car_electrics_get_ready (LrgCarElectrics *self,
                             LrgCarLoad       load)
{
	const LrgCarElectricsSpec *spec;
	LrgWiringReading           is;
	gdouble                    volts;
	guint                      i, alive = 0;

	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), 0.0);
	g_return_val_if_fail ((guint) load < N_LOADS, 0.0);

	spec = &self->spec;
	(void) lrg_wiring_read (self->wiring, self->wire[load], &is);
	if ((is.harm & (LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT)) != 0)
		return 0.0;
	if (load == LRG_CAR_LOAD_STARTER)
	{
		const gdouble ohms = get_ohms (self, FALSE) + get_way_ohms (spec) - COLD_OHMS * get_twelves (spec) / spec->cold_amps + get_winding_ohms (spec);

		return spec->starter_torque > 0.0 ? get_share (get_emf (self) / ohms / get_stall_amps (spec)) : 0.0;
	}
	if (spec->watts[load] <= 0.0)
		return 0.0;
	(void) lrg_wiring_read (self->wiring, get_fuse_part (self, load), &is);
	if (!is.closed)
		return 0.0;
	for (i = 0; i < MAX (kinds[load].bulbs, 1); i++)
	{
		(void) lrg_wiring_read (self->wiring, self->bulb[load][i], &is);
		alive += is.closed != FALSE;
	}
	/* before the first step there is only the battery */
	volts = self->last.volts > 0.0 ? self->last.volts : get_emf (self);
	return alive > 0 ? get_share (volts / (MADE_FOR * get_twelves (spec))) : 0.0;
}

void
lrg_car_electrics_set_demand (LrgCarElectrics *self,
                              LrgCarLoad       load,
                              gdouble          share)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));
	g_return_if_fail ((guint) load < N_LOADS);

	self->now.demand[load] = get_share (share);
}

/* ==========================================================================
 * The battery
 * ========================================================================== */

void
lrg_car_electrics_set_charge (LrgCarElectrics *self,
                              gdouble          charge)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));

	self->now.charge = get_share (charge);
	self->last.battery = self->now.charge;
}

void
lrg_car_electrics_set_worn (LrgCarElectrics *self,
                            gdouble          worn)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));

	self->now.worn = get_share (worn);
}

gdouble
lrg_car_electrics_get_worn (LrgCarElectrics *self)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), 0.0);

	return self->now.worn;
}

void
lrg_car_electrics_swap_battery (LrgCarElectrics *self,
                                gdouble          temperature)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));

	lrg_car_electrics_set_charge (self, 1.0);
	self->now.worn = 0.0;
	if (is_from (temperature, 150.0, 400.0))
		self->now.kelvin = self->last.battery_temperature = temperature;
}

gboolean
lrg_car_electrics_jump (LrgCarElectrics *self,
                        gdouble          volts,
                        gdouble          ohms)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);

	if (!is_from (volts, 0.0, MOST_VOLTS) || (volts > 0.0 && !is_from (ohms, 1e-4, 1e3)))
		return FALSE;
	self->now.jump_volts = volts;
	self->now.jump_ohms = volts > 0.0 ? ohms : 0.0;
	if (volts > 0.0)
	{
		(void) lrg_wiring_set_volts (self->wiring, self->donor, volts);
		(void) lrg_wiring_set_ohms (self->wiring, self->donor, ohms);
	}
	else
		self->jump_amps = 0.0;
	(void) lrg_wiring_set_closed (self->wiring, self->donor, volts > 0.0);
	return TRUE;
}

gdouble
lrg_car_electrics_get_jump_amps (LrgCarElectrics *self)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), 0.0);

	return self->jump_amps;
}

/* ==========================================================================
 * Faults
 * ========================================================================== */

static gboolean
is_of_load (LrgCarElectricsFault fault)
{
	return fault <= LRG_CAR_ELECTRICS_FAULT_BULB;
}

/* Whether a car of any kind has such a thing. */
static gboolean
can_be (LrgCarElectricsFault fault,
        guint                load,
        guint                bulb)
{
	switch (fault)
	{
	case LRG_CAR_ELECTRICS_FAULT_FUSE:
		return load < N_LOADS && kinds[load].shares != LRG_CAR_LOAD_LAST;
	case LRG_CAR_ELECTRICS_FAULT_CUT:
	case LRG_CAR_ELECTRICS_FAULT_SHORT:
		return load < N_LOADS;
	case LRG_CAR_ELECTRICS_FAULT_BULB:
		return load < N_LOADS && bulb < kinds[load].bulbs;
	case LRG_CAR_ELECTRICS_FAULT_BELT:
	case LRG_CAR_ELECTRICS_FAULT_ALTERNATOR:
	case LRG_CAR_ELECTRICS_FAULT_FLAT:
	case LRG_CAR_ELECTRICS_FAULT_OLD:
		return TRUE;
	default:
		return FALSE;
	}
}

/* Whether this one has it. */
static gboolean
is_there (LrgCarElectrics      *self,
          LrgCarElectricsFault  fault,
          guint                 load,
          guint                 bulb)
{
	const LrgCarElectricsSpec *spec = &self->spec;

	if (!can_be (fault, load, bulb))
		return FALSE;
	if (is_of_load (fault))
		return load == LRG_CAR_LOAD_STARTER ? spec->starter_torque > 0.0 : spec->watts[load] > 0.0 || load == LRG_CAR_LOAD_FUEL_PUMP;
	if (fault == LRG_CAR_ELECTRICS_FAULT_BELT)
		return spec->alternator > 0.0 && !spec->converter;
	return fault != LRG_CAR_ELECTRICS_FAULT_ALTERNATOR || spec->alternator > 0.0;
}

gboolean
lrg_car_electrics_add_fault (LrgCarElectrics      *self,
                             LrgCarElectricsFault  fault,
                             LrgCarLoad            load,
                             guint                 bulb)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);

	if (!is_there (self, fault, load, bulb))
		return FALSE;
	switch (fault)
	{
	case LRG_CAR_ELECTRICS_FAULT_FUSE:
		return lrg_wiring_set_closed (self->wiring, get_fuse_part (self, load), FALSE) || lrg_car_electrics_has_fault (self, fault, load, bulb);
	case LRG_CAR_ELECTRICS_FAULT_CUT:
		return lrg_wiring_harm (self->wiring, self->wire[load], LRG_WIRING_HARM_CUT, 0.5);
	case LRG_CAR_ELECTRICS_FAULT_SHORT:
		return lrg_wiring_harm (self->wiring, self->wire[load], LRG_WIRING_HARM_SHORT, 0.5);
	case LRG_CAR_ELECTRICS_FAULT_BULB:
		return lrg_wiring_set_closed (self->wiring, self->bulb[load][bulb], FALSE) || lrg_car_electrics_has_fault (self, fault, load, bulb);
	case LRG_CAR_ELECTRICS_FAULT_BELT:
		self->now.belt_torn = TRUE;
		return TRUE;
	case LRG_CAR_ELECTRICS_FAULT_ALTERNATOR:
		self->now.alternator_dead = TRUE;
		return TRUE;
	case LRG_CAR_ELECTRICS_FAULT_FLAT:
		lrg_car_electrics_set_charge (self, 0.0);
		return TRUE;
	case LRG_CAR_ELECTRICS_FAULT_OLD:
	default:
		lrg_car_electrics_set_worn (self, 1.0);
		return TRUE;
	}
}

gboolean
lrg_car_electrics_remove_fault (LrgCarElectrics      *self,
                                LrgCarElectricsFault  fault,
                                LrgCarLoad            load,
                                guint                 bulb)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);

	if (!is_there (self, fault, load, bulb))
		return FALSE;
	/* what is well stays as it is: a new bulb is cold, and a new wire too */
	if (!lrg_car_electrics_has_fault (self, fault, load, bulb))
		return TRUE;
	switch (fault)
	{
	case LRG_CAR_ELECTRICS_FAULT_FUSE:
		(void) lrg_wiring_renew (self->wiring, get_fuse_part (self, load));
		break;
	case LRG_CAR_ELECTRICS_FAULT_CUT:
	case LRG_CAR_ELECTRICS_FAULT_SHORT:
		(void) lrg_wiring_renew (self->wiring, self->wire[load]);
		break;
	case LRG_CAR_ELECTRICS_FAULT_BULB:
		(void) lrg_wiring_renew (self->wiring, self->bulb[load][bulb]);
		/* diodes are not renewed there, only switched off */
		(void) lrg_wiring_set_closed (self->wiring, self->bulb[load][bulb], TRUE);
		break;
	case LRG_CAR_ELECTRICS_FAULT_BELT:
		self->now.belt_torn = FALSE;
		break;
	case LRG_CAR_ELECTRICS_FAULT_ALTERNATOR:
		self->now.alternator_dead = FALSE;
		break;
	case LRG_CAR_ELECTRICS_FAULT_FLAT:
		lrg_car_electrics_set_charge (self, 1.0);
		break;
	case LRG_CAR_ELECTRICS_FAULT_OLD:
	default:
		lrg_car_electrics_swap_battery (self, NAN);
	}
	return TRUE;
}

gboolean
lrg_car_electrics_has_fault (LrgCarElectrics      *self,
                             LrgCarElectricsFault  fault,
                             LrgCarLoad            load,
                             guint                 bulb)
{
	LrgWiringReading is;

	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);

	if (!is_there (self, fault, load, bulb))
		return FALSE;
	switch (fault)
	{
	case LRG_CAR_ELECTRICS_FAULT_FUSE:
		(void) lrg_wiring_read (self->wiring, get_fuse_part (self, load), &is);
		return !is.closed;
	case LRG_CAR_ELECTRICS_FAULT_CUT:
		(void) lrg_wiring_read (self->wiring, self->wire[load], &is);
		return (is.harm & LRG_WIRING_HARM_CUT) != 0;
	case LRG_CAR_ELECTRICS_FAULT_SHORT:
		(void) lrg_wiring_read (self->wiring, self->wire[load], &is);
		return (is.harm & LRG_WIRING_HARM_SHORT) != 0;
	case LRG_CAR_ELECTRICS_FAULT_BULB:
		(void) lrg_wiring_read (self->wiring, self->bulb[load][bulb], &is);
		return !is.closed;
	case LRG_CAR_ELECTRICS_FAULT_BELT:
		return self->now.belt_torn;
	case LRG_CAR_ELECTRICS_FAULT_ALTERNATOR:
		return self->now.alternator_dead;
	case LRG_CAR_ELECTRICS_FAULT_FLAT:
		return self->now.charge < 0.02;
	case LRG_CAR_ELECTRICS_FAULT_OLD:
	default:
		return self->now.worn > 0.95;
	}
}

static gboolean
find_fault (const gchar           *name,
            LrgCarElectricsFault  *fault,
            LrgCarLoad            *load,
            guint                 *bulb,
            GError               **error)
{
	g_autoptr(GTypeClass) faults = g_type_class_ref (LRG_TYPE_CAR_ELECTRICS_FAULT);
	g_autoptr(GTypeClass) loads = g_type_class_ref (LRG_TYPE_CAR_LOAD);
	g_auto(GStrv)         words = g_strsplit (name, ":", 4);
	const guint           n = g_strv_length (words);
	const GEnumValue     *is = n > 0 ? g_enum_get_value_by_nick (G_ENUM_CLASS (faults), words[0]) : NULL;
	const GEnumValue     *of = n > 1 ? g_enum_get_value_by_nick (G_ENUM_CLASS (loads), words[1]) : NULL;
	guint64               which = 0;

	if (is != NULL && n == (!is_of_load (is->value) ? 1u : is->value == LRG_CAR_ELECTRICS_FAULT_BULB ? 3u : 2u) && (n == 1 || of != NULL) &&
	    (n < 3 || g_ascii_string_to_unsigned (words[2], 10, 0, N_BULBS, &which, NULL)))
	{
		*fault = (LrgCarElectricsFault) is->value;
		*load = of != NULL ? (LrgCarLoad) of->value : LRG_CAR_LOAD_STARTER;
		*bulb = (guint) which;
		if (can_be (*fault, *load, *bulb))
			return TRUE;
	}
	g_set_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_NAME, "The electrics of a car have no fault '%s'", name);
	return FALSE;
}

static gboolean
change_by_name (LrgCarElectrics  *self,
                const gchar      *name,
                gboolean          adds,
                GError          **error)
{
	LrgCarElectricsFault fault;
	LrgCarLoad           load;
	guint                bulb;

	if (!find_fault (name, &fault, &load, &bulb, error))
		return FALSE;
	if (adds ? lrg_car_electrics_add_fault (self, fault, load, bulb) : lrg_car_electrics_remove_fault (self, fault, load, bulb))
		return TRUE;
	g_set_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_NAME, "This car does not have what '%s' breaks", name);
	return FALSE;
}

gboolean
lrg_car_electrics_add_fault_by_name (LrgCarElectrics  *self,
                                     const gchar      *name,
                                     GError          **error)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	return change_by_name (self, name, TRUE, error);
}

gboolean
lrg_car_electrics_remove_fault_by_name (LrgCarElectrics  *self,
                                        const gchar      *name,
                                        GError          **error)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	return change_by_name (self, name, FALSE, error);
}

/* Goes through all that can be; @self NULL: names them all, else those it has. */
static gchar **
list_faults (LrgCarElectrics *self)
{
	g_autoptr(GTypeClass) faults = g_type_class_ref (LRG_TYPE_CAR_ELECTRICS_FAULT);
	GPtrArray            *out = g_ptr_array_new ();
	guint                 f, i, k;

	for (f = 0; f <= LRG_CAR_ELECTRICS_FAULT_OLD; f++)
	{
		const LrgCarElectricsFault fault = (LrgCarElectricsFault) f;
		const gchar               *nick = g_enum_get_value (G_ENUM_CLASS (faults), (gint) f)->value_nick;
		const gboolean             wide = !is_of_load (fault), bulbs = fault == LRG_CAR_ELECTRICS_FAULT_BULB;

		for (i = 0; i < (wide ? 1u : (guint) N_LOADS); i++)
			for (k = 0; k < (bulbs ? N_BULBS : 1u); k++)
			{
				/* a fuse is named by the load that it is there for */
				if (!can_be (fault, i, k) || (fault == LRG_CAR_ELECTRICS_FAULT_FUSE && kinds[i].shares != (LrgCarLoad) i))
					continue;
				if (self != NULL && !lrg_car_electrics_has_fault (self, fault, (LrgCarLoad) i, k))
					continue;
				g_ptr_array_add (out, wide ? g_strdup (nick) : bulbs ? g_strdup_printf ("%s:%s:%u", nick, get_nick (i), k) :
				                 g_strdup_printf ("%s:%s", nick, get_nick (i)));
			}
	}
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

gchar **
lrg_car_electrics_list_faults (LrgCarElectrics *self)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), NULL);

	return list_faults (self);
}

gchar **
lrg_car_electrics_list_possible_faults (void)
{
	return list_faults (NULL);
}

void
lrg_car_electrics_repair (LrgCarElectrics *self)
{
	g_auto(GStrv) names = NULL;
	guint         i;

	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));

	names = list_faults (self);
	for (i = 0; names[i] != NULL; i++)
		(void) change_by_name (self, names[i], FALSE, NULL);
}

guint
lrg_car_electrics_flood (LrgCarElectrics *self,
                         gdouble          depth)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), 0);

	for (i = 0; i < N_LOADS; i++)
		if (depth >= kinds[i].drowns && is_there (self, LRG_CAR_ELECTRICS_FAULT_SHORT, i, 0) &&
		    !lrg_car_electrics_has_fault (self, LRG_CAR_ELECTRICS_FAULT_SHORT, (LrgCarLoad) i, 0) &&
		    lrg_car_electrics_add_fault (self, LRG_CAR_ELECTRICS_FAULT_SHORT, (LrgCarLoad) i, 0))
			n++;
	if (depth >= ALTERNATOR_DROWNS && !self->spec.converter && !self->now.alternator_dead &&
	    lrg_car_electrics_add_fault (self, LRG_CAR_ELECTRICS_FAULT_ALTERNATOR, LRG_CAR_LOAD_STARTER, 0))
		n++;
	return n;
}

LrgWiring *
lrg_car_electrics_get_wiring (LrgCarElectrics *self)
{
	g_return_val_if_fail (LRG_IS_CAR_ELECTRICS (self), NULL);

	return self->wiring;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_car_electrics_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "car-electrics";
}

#define NUMBERS (12 + 11 + 9 + 6 * N_LOADS + N_LOADS * N_BULBS + 1)

/* every number, in one order for writing and reading */
static guint
list_numbers (LrgCarElectricsSpec   *spec,
              Now                   *now,
              LrgCarElectricsOutput *last,
              gdouble              (*light)[N_BULBS],
              gdouble               *jump_amps,
              gdouble              **out)
{
	guint n = 0, i, k;

	out[n++] = &spec->volts;
	out[n++] = &spec->capacity;
	out[n++] = &spec->cold_amps;
	out[n++] = &spec->charge;
	out[n++] = &spec->worn;
	out[n++] = &spec->alternator;
	out[n++] = &spec->alternator_ratio;
	out[n++] = &spec->regulator;
	out[n++] = &spec->starter_torque;
	out[n++] = &spec->starter_rpm;
	out[n++] = &spec->ignition;
	out[n++] = &spec->standby;
	out[n++] = &now->charge;
	out[n++] = &now->worn;
	out[n++] = &now->kelvin;
	out[n++] = &now->emf;
	out[n++] = &now->ohms;
	out[n++] = &now->makes;
	out[n++] = &now->jump_volts;
	out[n++] = &now->jump_ohms;
	out[n++] = &now->starved;
	out[n++] = &now->blink;
	out[n++] = &last->volts;
	out[n++] = &last->amps;
	out[n++] = &last->battery;
	out[n++] = &last->battery_temperature;
	out[n++] = &last->alternator;
	out[n++] = &last->alternator_watts;
	out[n++] = &last->torque;
	out[n++] = &last->starter;
	out[n++] = &last->starter_amps;
	out[n++] = jump_amps;
	for (i = 0; i < N_LOADS; i++)
	{
		out[n++] = &spec->watts[i];
		out[n++] = &spec->fuses[i];
		out[n++] = &now->demand[i];
		out[n++] = &now->takes[i];
		out[n++] = &last->lit[i];
		for (k = 0; k < N_BULBS; k++)
			out[n++] = &light[i][k];
	}
	return n;
}

static void
lrg_car_electrics_save_state (LrgSimStateful *stateful,
                              LrgStateBuffer *buffer)
{
	LrgCarElectrics *self = LRG_CAR_ELECTRICS (stateful);
	const Now       *now = &self->now;
	gdouble         *numbers[NUMBERS];
	const guint      n = list_numbers (&self->spec, &self->now, &self->last, self->light, &self->jump_amps, numbers);
	guint            i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_uint32 (buffer, self->spec.led);
	lrg_state_buffer_write_uint32 (buffer, now->on);
	lrg_state_buffer_write_uint32 (buffer, (self->spec.converter ? 1u : 0u) | (now->filling ? 2u : 0u) | (now->belt_torn ? 4u : 0u) | (now->alternator_dead ? 8u : 0u) |
	                               (self->last.sparks ? 16u : 0u) | (self->last.charging ? 32u : 0u) | (self->last.warning ? 64u : 0u));
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->wiring), buffer);
}

static gboolean
is_sane (const LrgCarElectricsSpec *spec,
         const Now                 *now,
         gdouble                  **numbers,
         guint                      n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!is_from (*numbers[i], -1e9, 1e9))
			return FALSE;
	if (find_wrong (spec) != NULL || !is_from (now->charge, 0.0, 1.0) || !is_from (now->worn, 0.0, 1.0) || !is_from (now->kelvin, 150.0, 400.0) ||
	    !is_from (now->starved, 0.0, 1.0) || !is_from (now->blink, 0.0, 1.0) || !is_from (now->jump_volts, 0.0, MOST_VOLTS) || (now->on >> (N_LOADS + 1)) != 0)
		return FALSE;
	for (i = 0; i < N_LOADS; i++)
		if (!is_from (now->demand[i], 0.0, 1.0) || !is_from (now->takes[i], 0.0, 1e4))
			return FALSE;
	return TRUE;
}

/* Whether the parts of @wiring are those that build () makes: what is read from it goes by
 * their numbers. */
static gboolean
is_ours (LrgCarElectrics *self,
         LrgWiring       *wiring)
{
	guint             n, m, i;
	g_autofree guint *mine = lrg_wiring_list (self->wiring, &n);
	g_autofree guint *theirs = lrg_wiring_list (wiring, &m);

	if (n != m)
		return FALSE;
	for (i = 0; i < n; i++)
	{
		LrgWiringPart a, b;

		if (mine[i] != theirs[i] || g_strcmp0 (lrg_wiring_get_name (self->wiring, mine[i]), lrg_wiring_get_name (wiring, theirs[i])) != 0 ||
		    !lrg_wiring_get (self->wiring, mine[i], &a) || !lrg_wiring_get (wiring, theirs[i], &b) || g_strcmp0 (a.from, b.from) != 0 || g_strcmp0 (a.to, b.to) != 0)
			return FALSE;
		/* a lamp may be one of diodes in the other car */
		if (a.kind != b.kind && !((a.kind == LRG_WIRING_KIND_LAMP || a.kind == LRG_WIRING_KIND_LOAD) && (b.kind == LRG_WIRING_KIND_LAMP || b.kind == LRG_WIRING_KIND_LOAD)))
			return FALSE;
	}
	return TRUE;
}

static gboolean
lrg_car_electrics_load_state (LrgSimStateful  *stateful,
                              LrgStateBuffer  *buffer,
                              GError         **error)
{
	LrgCarElectrics          *self = LRG_CAR_ELECTRICS (stateful);
	const guint32             version = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(LrgWiring)      wiring = lrg_wiring_new ();
	g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) same = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	LrgCarElectricsSpec       spec;
	Now                       now;
	LrgCarElectricsOutput     last;
	gdouble                   light[N_LOADS][N_BULBS], jump_amps = 0.0;
	gdouble                  *numbers[NUMBERS];
	guint32                   bits;
	guint                     i, n;

	memset (&spec, 0, sizeof spec);
	memset (&now, 0, sizeof now);
	memset (&last, 0, sizeof last);
	n = list_numbers (&spec, &now, &last, light, &jump_amps, numbers);
	for (i = 0; i < n; i++)
		*numbers[i] = lrg_state_buffer_read_double (buffer);
	spec.led = lrg_state_buffer_read_uint32 (buffer);
	now.on = lrg_state_buffer_read_uint32 (buffer);
	bits = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* into another one first: only one with these very parts will do */
	if (version != STATE_VERSION || bits > 127u || !is_sane (&spec, &now, numbers, n) ||
	    !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (wiring), buffer, NULL) || !is_ours (self, wiring))
	{
		g_set_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_STATE,
		             "The state of the electrics of a car is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (wiring), again);
	bytes = lrg_state_buffer_to_bytes (again);
	same = lrg_state_buffer_new_from_bytes (bytes);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->wiring), same, error))
		return FALSE;
	spec.converter = (bits & 1u) != 0;
	now.filling = (bits & 2u) != 0;
	now.belt_torn = (bits & 4u) != 0;
	now.alternator_dead = (bits & 8u) != 0;
	last.sparks = (bits & 16u) != 0;
	last.charging = (bits & 32u) != 0;
	last.warning = (bits & 64u) != 0;
	self->spec = spec;
	self->now = now;
	self->last = last;
	memcpy (self->light, light, sizeof light);
	self->jump_amps = jump_amps;
	return TRUE;
}

static void
lrg_car_electrics_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_car_electrics_get_state_id;
	iface->save_state = lrg_car_electrics_save_state;
	iface->load_state = lrg_car_electrics_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_car_electrics_finalize (GObject *object)
{
	LrgCarElectrics *self = LRG_CAR_ELECTRICS (object);

	g_clear_object (&self->wiring);
	G_OBJECT_CLASS (lrg_car_electrics_parent_class)->finalize (object);
}

static void
lrg_car_electrics_class_init (LrgCarElectricsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_car_electrics_finalize;
}

static void
lrg_car_electrics_init (LrgCarElectrics *self)
{
	self->wiring = lrg_wiring_new ();
}

LrgCarElectrics *
lrg_car_electrics_new (const LrgCarElectricsSpec  *spec,
                       gdouble                     temperature,
                       GError                    **error)
{
	LrgCarElectrics *self;
	guint            i;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_car_electrics_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_CAR_ELECTRICS, NULL);
	self->spec = *spec;
	self->now.charge = spec->charge;
	self->now.worn = spec->worn;
	self->now.kelvin = is_from (temperature, 150.0, 400.0) ? temperature : 293.15;
	for (i = 0; i < N_LOADS; i++)
		self->now.takes[i] = spec->watts[i];
	self->last.battery = spec->charge;
	self->last.battery_temperature = self->now.kelvin;
	self->last.sparks = TRUE;
	build (self);
	if (self->failed != NULL)
	{
		g_set_error (error, LRG_CAR_ELECTRICS_ERROR, LRG_CAR_ELECTRICS_ERROR_VALUE, "The wires of a car: %s", self->failed->message);
		g_clear_error (&self->failed);
		g_object_unref (self);
		return NULL;
	}
	tell_battery (self);
	return self;
}

void
lrg_car_electrics_get_spec (LrgCarElectrics     *self,
                            LrgCarElectricsSpec *out)
{
	g_return_if_fail (LRG_IS_CAR_ELECTRICS (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}
