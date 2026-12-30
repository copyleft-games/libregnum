/* lrg-tire-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireAir: the air in the tires of a vehicle.
 *
 * Each tire is one lump of rubber and air at one temperature.  Its room does not change, so
 * its pressure is that of an ideal gas by mass and temperature.  What is more in it than
 * at the pressure outside goes to nothing by an exponential over each step, with the flow
 * that its holes have at the beginning of the step: that is right for a small hole and
 * cannot overshoot for a large one.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-air-hole-private.h"
#include "lrg-tire-air.h"

#define STATE_VERSION 1u

#define TIRES    (2 * LRG_TIRE_AIR_AXLES)
#define ZERO     273.15
#define AIR      101325.0       /* Pa: the standard atmosphere, ISO 2533 */
#define FILLED   293.15         /* K at which the pressure of the plate is meant */
#define MOST     5000.0         /* kPa */
#define COLDEST  173.15         /* K */
#define HOTTEST  673.15

/* share of the ring between rim and tread, by width and sidewall, that is air: gives 30 l
 * for 205/55R16.  A guess */
#define ROUNDED  0.8
/* kg of a tire by m3 of its ring: 9 kg for 205/55R16.  A guess; truck tires follow it */
#define RUBBER   240.0
/* J/(kg K) of rubber, cord and steel together; rubber alone has some 1900 */
#define HOLDS    1800.0
/* W/(m2 K): still air, and more by m/s.  Fitted so that a car at 100 km/h gets some 28 kPa
 * (4 psi) more, which is what makers and NHTSA tell drivers to reckon with. */
#define STILL    6.0
#define BY_SPEED 2.2
/* as LrgTire has it, after SAE J2452 */
#define ROLL_BY_PRESSURE (-0.4)
#define ROLL_BY_LOAD     0.15
/* A flat one rubs on itself and on the rim: that many times the rolling resistance on top.
 * A guess, and half of it for stiff sides that touch nothing; an ordinary one has some 70
 * degrees when it comes apart, and far more where it rubs. */
#define FLAT_RUBS 6.0
/* share of its pressure below which it stands on its sides.  A guess */
#define FLAT     0.2
/* FMVSS 138, S4.2: the lamp must tell of 25 % less than the plate says */
#define LOW      0.75
/* m that a flat one lasts at FLAT_SPEED: an ordinary one some 3 km, a guess; run-flat ones
 * 80 km at 80 km/h, ISO 16992 */
#define LASTS    3000.0
#define RUNS_FLAT 80000.0
#define FLAT_SPEED 22.2
/* kPa: the mean that passenger radials burst at with water, 208 psi, in a study for the DOT.
 * Tires for more pressure: a guess, four times theirs. */
#define BURST    1430.0
#define BURST_BY 4.0
/* K at which rubber and its bond to the cord begin to lose strength, and at which a quarter
 * is left: guesses; rubber is vulcanized near 430 K, and goes back from there */
#define SOFTENS  393.15
#define SOFT     473.15
#define SOFT_LEFT 0.25
/* m2: what a burst tears open.  A guess */
#define TEAR     5e-3
/* N that FMVSS 139, S6.6 asks a bead to stay on for by width, at 180 kPa for a tire of 230 */
#define SEAT_AT  0.78
/* share of it that is there without air: the bead sits tight on its hump.  A guess, with
 * which 1 g takes a car tire off its rim at some 60 kPa.  US patent 6889542 has 1 bar. */
#define SEAT_DRY 0.1
/* kPa off its target from which on central lines begin again; and that near it is there */
#define AGAIN    5.0
#define THERE    0.2
/* m/s: slower is standing */
#define STANDS   0.5

/* All numbers of the state, so that saving and checking is one loop. */
typedef struct
{
	gdouble air[TIRES];      /* kg in it */
	gdouble kelvin[TIRES];
	gdouble hole[TIRES];     /* m2 */
	gdouble damage[TIRES];   /* 0 to 1 */
	gdouble target[TIRES];   /* kPa, -1: none */
	gdouble load[TIRES];     /* N, and so on: what the wheels do */
	gdouble side[TIRES];
	gdouble speed[TIRES];
	gdouble leaving[TIRES];  /* kg/s */
	gdouble outside;         /* K */
	gdouble around;          /* Pa */
} Numbers;

#define N_NUMBERS (sizeof (Numbers) / sizeof (gdouble))

/* bits of what is yes or no for a tire */
#define IS_OFF     (1u << 0)
#define IS_TORN    (1u << 1)
#define IS_OPEN    (1u << 2)    /* its valve */
#define IS_BUSY    (1u << 3)    /* on the way to its target */
#define IS_ALL     15u

struct _LrgTireAir
{
	GObject        parent_instance;

	LrgTireAirSpec spec;
	Numbers        is;
	guint8         flags[TIRES];
	gboolean       pumping;
	guint          bangs;
};

enum
{
	SIGNAL_BANG,
	SIGNAL_CAME_OFF,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_tire_air_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireAir, lrg_tire_air, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tire_air_stateful_init))

G_DEFINE_QUARK (lrg-tire-air-error-quark, lrg_tire_air_error)

GType
lrg_tire_air_state_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_TIRE_AIR_STATE_WELL, "LRG_TIRE_AIR_STATE_WELL", "well" },
			{ LRG_TIRE_AIR_STATE_LOW, "LRG_TIRE_AIR_STATE_LOW", "low" },
			{ LRG_TIRE_AIR_STATE_FLAT, "LRG_TIRE_AIR_STATE_FLAT", "flat" },
			{ LRG_TIRE_AIR_STATE_OFF_RIM, "LRG_TIRE_AIR_STATE_OFF_RIM", "off-rim" },
			{ LRG_TIRE_AIR_STATE_TORN, "LRG_TIRE_AIR_STATE_TORN", "torn" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgTireAirState", values));
	}
	return type;
}

/* ==========================================================================
 * What tires there are
 * ========================================================================== */

/* FALSE for NAN too */
static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return value >= least && value <= most;
}

gboolean
lrg_tire_air_spec_set_size (LrgTireAirSpec *spec,
                            guint           axle,
                            gdouble         width,
                            gdouble         sidewall,
                            gdouble         rim_radius,
                            gdouble         pressure,
                            gdouble         load)
{
	const gdouble middle = rim_radius + 0.5 * sidewall;
	const gdouble outer = rim_radius + sidewall;
	const gdouble ring = 2.0 * G_PI * middle * width * sidewall;
	gdouble       seat;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (axle >= LRG_TIRE_AIR_AXLES || !is_from (width, 0.01, 3.0) || !is_from (sidewall, 0.005, 2.0) || !is_from (rim_radius, 0.01, 3.0) ||
	    !is_from (pressure, 5.0, 2000.0) || !is_from (load, 10.0, 1e7))
		return FALSE;
	spec->pressure[axle] = pressure;
	spec->volume[axle] = ROUNDED * ring;
	/* the tread and both sides */
	spec->surface[axle] = 2.0 * G_PI * outer * width + 2.0 * G_PI * (outer * outer - rim_radius * rim_radius);
	spec->mass[axle] = RUBBER * ring;
	spec->load[axle] = load;
	spec->rolling[axle] = 0.01;
	spec->burst[axle] = MAX (BURST, BURST_BY * pressure);
	/* 6670, 8890 and 11120 N by width; heavier tires than cars have: a guess by load */
	seat = width < 0.160 ? 6670.0 : width < 0.205 ? 8890.0 : 11120.0;
	spec->seat[axle] = MAX (seat, load > 10000.0 ? 1.5 * load : 0.0);
	return TRUE;
}

gboolean
lrg_tire_air_spec_init (LrgTireAirSpec *spec,
                        guint           n_axles)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (n_axles < 1 || n_axles > LRG_TIRE_AIR_AXLES)
		return FALSE;
	spec->n_axles = n_axles;
	for (i = 0; i < LRG_TIRE_AIR_AXLES; i++)
		(void) lrg_tire_air_spec_set_size (spec, i, 0.205, 0.1128, 0.2032, 230.0, 4000.0);
	/* tests of car tires that stood for months find 1 to 3 % (NIST and NHTSA, ASTM F1112) */
	spec->seep = 0.02;
	/* what is sold for 12 V says 35 l/min and 10 bar at most */
	spec->compressor = 35e-3 / 60.0;
	spec->compressor_most = 1000.0;
	spec->valve = 1e-6;
	return TRUE;
}

gboolean
lrg_tire_air_spec_check (const LrgTireAirSpec  *spec,
                         GError               **error)
{
	const gchar *wrong = NULL;
	guint        i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (spec->n_axles < 1 || spec->n_axles > LRG_TIRE_AIR_AXLES)
		wrong = "n_axles";
	for (i = 0; i < spec->n_axles && wrong == NULL; i++)
	{
		if (!is_from (spec->pressure[i], 5.0, 2000.0))
			wrong = "pressure";
		else if (!is_from (spec->volume[i], 1e-5, 50.0))
			wrong = "volume";
		else if (!is_from (spec->surface[i], 1e-3, 500.0))
			wrong = "surface";
		else if (!is_from (spec->mass[i], 0.01, 1e5))
			wrong = "mass";
		else if (!is_from (spec->load[i], 10.0, 1e7))
			wrong = "load";
		else if (!is_from (spec->rolling[i], 0.0, 1.0))
			wrong = "rolling";
		else if (!is_from (spec->burst[i], 1.2 * spec->pressure[i], MOST * 2.0))
			wrong = "burst (from 1.2 times the pressure on)";
		else if (!is_from (spec->seat[i], 1.0, 1e8))
			wrong = "seat";
	}
	if (wrong == NULL && !is_from (spec->seep, 0.0, 0.99))
		wrong = "seep";
	if (wrong == NULL && !is_from (spec->compressor, 0.0, 10.0))
		wrong = "compressor";
	if (wrong == NULL && !is_from (spec->compressor_most, 10.0, MOST))
		wrong = "compressor_most";
	if (wrong == NULL && !is_from (spec->valve, 0.0, 1e-2))
		wrong = "valve";
	if (wrong != NULL)
		g_set_error (error, LRG_TIRE_AIR_ERROR, LRG_TIRE_AIR_ERROR_VALUE, "There are no tires with such a %s", wrong);
	return wrong == NULL;
}

/* ==========================================================================
 * One tire
 * ========================================================================== */

/* kg that are in it at @pascal, absolute */
static gdouble
get_air_at (const LrgTireAir *self,
            guint             i,
            gdouble           pascal)
{
	return pascal * self->spec.volume[i / 2] / (LRG_AIR_GAS * self->is.kelvin[i]);
}

/* kPa above the air outside; when it is cold and nothing gets in, less than nothing */
static gdouble
get_over (const LrgTireAir *self,
          guint             i)
{
	return (self->is.air[i] * LRG_AIR_GAS * self->is.kelvin[i] / self->spec.volume[i / 2] - self->is.around) * 1e-3;
}

static void
renew (LrgTireAir *self,
       guint       i)
{
	Numbers *is = &self->is;

	/* filled for 20 degrees and the sea, whatever it is outside: so it is lower in winter */
	is->kelvin[i] = is->outside;
	is->air[i] = (self->spec.pressure[MIN (i / 2, self->spec.n_axles - 1)] * 1e3 + AIR) * self->spec.volume[i / 2] / (LRG_AIR_GAS * FILLED);
	is->hole[i] = is->damage[i] = is->leaving[i] = 0.0;
	self->flags[i] = 0;
}

static gboolean
is_there (LrgTireAir *self,
          guint       axle,
          guint       side)
{
	return axle < self->spec.n_axles && side < 2;
}

static void
tear (LrgTireAir *self,
      guint       i)
{
	self->flags[i] |= IS_TORN;
	self->flags[i] &= (guint8) ~IS_BUSY;
	self->is.hole[i] = TEAR;
	self->bangs++;
}

/* The share of its strength that heat has left. */
static gdouble
get_firm (gdouble kelvin)
{
	return CLAMP (1.0 - (1.0 - SOFT_LEFT) * (kelvin - SOFTENS) / (SOFT - SOFTENS), SOFT_LEFT, 1.0);
}

/* Heat of rolling, and what the wind takes. */
static void
warm (LrgTireAir *self,
      guint       i,
      gdouble     seconds)
{
	const LrgTireAirSpec *spec = &self->spec;
	Numbers              *is = &self->is;
	const guint           axle = i / 2;
	const gdouble         speed = fabs (is->speed[i]);
	const gdouble         takes = (STILL + BY_SPEED * speed) * spec->surface[axle];
	gdouble               watts = 0.0, ends;

	if (is->load[i] > 0.0 && speed > 0.0)
	{
		const gdouble has = MAX (get_over (self, i), 0.0) / spec->pressure[axle];

		watts = spec->rolling[axle] * lrg_det_pow (MAX (has, 0.05), ROLL_BY_PRESSURE) * lrg_det_pow (is->load[i] / spec->load[axle], ROLL_BY_LOAD);
		watts += (spec->run_flat ? 0.5 : 1.0) * FLAT_RUBS * spec->rolling[axle] * MAX (1.0 - has / FLAT, 0.0);
		watts *= is->load[i] * speed;
	}
	ends = is->outside + watts / takes;
	is->kelvin[i] = ends + (is->kelvin[i] - ends) * lrg_det_exp (-takes * seconds / (HOLDS * spec->mass[axle]));
	is->kelvin[i] = CLAMP (is->kelvin[i], COLDEST, HOTTEST);
}

/* What gets through its holes and through the rubber. */
static void
leak (LrgTireAir *self,
      guint       i,
      gdouble     area,
      gdouble     seconds)
{
	Numbers      *is = &self->is;
	const gdouble rests = get_air_at (self, i, is->around);
	const gdouble more = is->air[i] - rests;
	const gdouble inside = is->air[i] * LRG_AIR_GAS * is->kelvin[i] / self->spec.volume[i / 2];
	gdouble       by = 0.0, left;

	is->leaving[i] = 0.0;
	if (fabs (more) < 1e-12)
		return;
	if (area > 0.0)
		by = lrg_air_hole_get_flow (inside, is->around, is->kelvin[i], area) / more;
	/* seep is by 30 days */
	if (more > 0.0 && self->spec.seep > 0.0)
		by -= lrg_det_log (1.0 - self->spec.seep) / (30.0 * 86400.0);
	left = more * lrg_det_exp (-MIN (by * seconds, 700.0));
	is->air[i] = rests + left;
	if (area > 0.0 && more > 0.0)
		is->leaving[i] = MAX (more - left, 0.0) / seconds;
}

/* TRUE when it just came off its rim */
static gboolean
pull_off (LrgTireAir *self,
          guint       i)
{
	const LrgTireAirSpec *spec = &self->spec;
	const guint           axle = i / 2;
	const gdouble         has = MAX (get_over (self, i), 0.0) / (SEAT_AT * spec->pressure[axle]);

	if (spec->bead_lock || (self->flags[i] & (IS_OFF | IS_TORN)) != 0 || fabs (self->is.side[i]) <= spec->seat[axle] * (SEAT_DRY + (1.0 - SEAT_DRY) * has))
		return FALSE;
	self->flags[i] |= IS_OFF;
	return TRUE;
}

/* TRUE when it just burst */
static gboolean
wear_out (LrgTireAir *self,
          guint       i,
          gdouble     seconds)
{
	const LrgTireAirSpec *spec = &self->spec;
	Numbers              *is = &self->is;
	const guint           axle = i / 2;
	const gdouble         over = get_over (self, i);
	const gdouble         speed = fabs (is->speed[i]);

	if ((self->flags[i] & IS_TORN) != 0)
		return FALSE;
	if (is->load[i] > 0.0 && over < FLAT * spec->pressure[axle])
	{
		const gdouble fast = speed / FLAT_SPEED;

		/* as fast again does twice the harm by m, and a crawl half of it: a guess */
		is->damage[i] += speed * seconds * (0.5 + 0.5 * fast) / (spec->run_flat ? RUNS_FLAT : LASTS);
		is->damage[i] = MIN (is->damage[i], 1.0);
	}
	if (is->damage[i] < 1.0 && over <= spec->burst[axle] * get_firm (is->kelvin[i]) * (1.0 - 0.9 * is->damage[i]))
		return FALSE;
	tear (self, i);
	return TRUE;
}

/* ==========================================================================
 * Compressor and valves
 * ========================================================================== */

static gboolean
may_pump (LrgTireAir *self,
          guint       i)
{
	return (self->flags[i] & IS_BUSY) != 0 && (self->spec.central || fabs (self->is.speed[i]) < STANDS);
}

/* whether it has too little, by more than a hair */
static gboolean
waits_for_air (LrgTireAir *self,
               guint       i)
{
	return may_pump (self, i) && (self->flags[i] & (IS_TORN | IS_OFF)) == 0 && get_over (self, i) < self->is.target[i] - THERE;
}

gboolean
lrg_tire_air_wants_compressor (LrgTireAir *self)
{
	guint i;

	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!(self->spec.compressor > 0.0))
		return FALSE;
	for (i = 0; i < 2 * self->spec.n_axles; i++)
		if (waits_for_air (self, i))
			return TRUE;
	return FALSE;
}

static void
pump (LrgTireAir *self,
      gdouble     power,
      gdouble     seconds)
{
	const LrgTireAirSpec *spec = &self->spec;
	Numbers              *is = &self->is;
	guint                 i, n = 0;

	self->pumping = FALSE;
	for (i = 0; i < 2 * spec->n_axles; i++)
	{
		/* what is kept at a target begins again when it went off it */
		if (spec->central && is->target[i] >= 0.0 && fabs (get_over (self, i) - is->target[i]) > AGAIN)
			self->flags[i] |= IS_BUSY;
		if (waits_for_air (self, i))
			n++;
	}
	if (n == 0 || !(spec->compressor > 0.0 && power > 0.0))
		return;
	self->pumping = TRUE;
	for (i = 0; i < 2 * spec->n_axles; i++)
	{
		gdouble over, flow;

		if (!waits_for_air (self, i))
			continue;
		over = MAX (get_over (self, i), 0.0);
		/* a piston leaves some air behind at the top of its stroke: less goes in the more
		 * there is, until nothing does */
		flow = is->around / (LRG_AIR_GAS * is->outside) * spec->compressor * power / n * MAX (1.0 - over / spec->compressor_most, 0.0);
		is->air[i] = MIN (is->air[i] + flow * seconds, get_air_at (self, i, is->target[i] * 1e3 + is->around));
	}
}

/* m2 that is open by a valve on the way down to a target */
static gdouble
get_valve (LrgTireAir *self,
           guint       i)
{
	if ((self->flags[i] & IS_OPEN) != 0)
		return self->spec.valve;
	return may_pump (self, i) && get_over (self, i) > self->is.target[i] + THERE ? self->spec.valve : 0.0;
}

/* Has it what it is to have? */
static void
arrive (LrgTireAir *self,
        guint       i)
{
	if ((self->flags[i] & IS_BUSY) == 0 || fabs (get_over (self, i) - self->is.target[i]) > THERE * 1.001)
		return;
	self->flags[i] &= (guint8) ~IS_BUSY;
	if (!self->spec.central)
		self->is.target[i] = -1.0;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* What it is like outside; numbers that are none change nothing. */
static void
feel (LrgTireAir *self,
      gdouble     outside,
      gdouble     air)
{
	if (isfinite (outside))
		self->is.outside = CLAMP (outside + ZERO, COLDEST, 400.0);
	if (isfinite (air))
		self->is.around = CLAMP (air, 100.0, 1e7);
}

void
lrg_tire_air_step (LrgTireAir       *self,
                   gdouble           outside,
                   gdouble           air,
                   gdouble           power,
                   gdouble           seconds,
                   LrgTireAirOutput *out)
{
	guint8 did[TIRES];
	guint  i, n;

	g_return_if_fail (LRG_IS_TIRE_AIR (self));

	memset (did, 0, sizeof did);
	n = 2 * self->spec.n_axles;
	if (seconds > 0.0)
	{
		seconds = MIN (seconds, 1.0);
		feel (self, outside, air);
		pump (self, is_from (power, 0.0, 1.0) ? power : 0.0, seconds);
		for (i = 0; i < n; i++)
		{
			const gdouble valve = get_valve (self, i);
			const gdouble hole = (self->flags[i] & IS_OFF) != 0 ? TEAR : self->is.hole[i];
			gdouble       least = 0.0;

			warm (self, i, seconds);
			/* the valve closes when it is so far, also in the middle of a step */
			if (valve > 0.0 && (self->flags[i] & IS_OPEN) == 0 && hole <= 0.0)
				least = MIN (get_air_at (self, i, self->is.target[i] * 1e3 + self->is.around), self->is.air[i]);
			leak (self, i, hole + valve, seconds);
			self->is.air[i] = MAX (self->is.air[i], least);
			if (pull_off (self, i))
				did[i] = 2;
			if (wear_out (self, i, seconds))
				did[i] = 1;
			arrive (self, i);
		}
	}
	if (out != NULL)
		lrg_tire_air_read (self, out);

	/* last, when all is worked out: who is told may do anything with it */
	g_object_ref (self);
	for (i = 0; i < n; i++)
		if (did[i] != 0)
			g_signal_emit (self, signals[did[i] == 1 ? SIGNAL_BANG : SIGNAL_CAME_OFF], 0, i / 2, i % 2);
	g_object_unref (self);
}

void
lrg_tire_air_wait (LrgTireAir *self,
                   gdouble     outside,
                   gdouble     air,
                   gdouble     seconds)
{
	gdouble step = 1.0;
	guint   i;

	g_return_if_fail (LRG_IS_TIRE_AIR (self));

	if (!(seconds > 0.0))
		return;
	feel (self, outside, air);
	seconds = MIN (seconds, 1e9);
	/* It gets slower and slower, so the steps get longer: 2 % each, some 850 for the most */
	while (seconds > 0.0)
	{
		const gdouble now = MIN (step, seconds);

		for (i = 0; i < 2 * self->spec.n_axles; i++)
		{
			const gdouble hole = (self->flags[i] & IS_OFF) != 0 ? TEAR : self->is.hole[i];

			self->is.speed[i] = self->is.side[i] = 0.0;
			warm (self, i, now);
			leak (self, i, hole + ((self->flags[i] & IS_OPEN) != 0 ? self->spec.valve : 0.0), now);
		}
		seconds -= now;
		step *= 1.02;
	}
	self->pumping = FALSE;
}

void
lrg_tire_air_read (LrgTireAir       *self,
                   LrgTireAirOutput *out)
{
	guint i;

	g_return_if_fail (LRG_IS_TIRE_AIR (self));
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	for (i = 0; i < 2 * self->spec.n_axles; i++)
	{
		const gdouble over = MAX (get_over (self, i), 0.0);
		const gdouble by = over / self->spec.pressure[i / 2];

		out->pressure[i] = over;
		out->temperature[i] = self->is.kelvin[i] - ZERO;
		out->leaving[i] = self->is.leaving[i];
		if ((self->flags[i] & IS_TORN) != 0)
			out->state[i] = LRG_TIRE_AIR_STATE_TORN;
		else if ((self->flags[i] & IS_OFF) != 0)
			out->state[i] = LRG_TIRE_AIR_STATE_OFF_RIM;
		else if (by < FLAT)
			out->state[i] = LRG_TIRE_AIR_STATE_FLAT;
		else if (by <= LOW)
			out->state[i] = LRG_TIRE_AIR_STATE_LOW;
		out->low = out->low || out->state[i] != LRG_TIRE_AIR_STATE_WELL;
	}
	out->pumping = self->pumping;
	out->bangs = self->bangs;
}

/* ==========================================================================
 * What happens to them
 * ========================================================================== */

gboolean
lrg_tire_air_set_wheel (LrgTireAir *self,
                        guint       axle,
                        guint       side,
                        gdouble     load,
                        gdouble     side_force,
                        gdouble     speed)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side))
		return FALSE;
	self->is.load[2 * axle + side] = isfinite (load) ? CLAMP (load, 0.0, 1e8) : 0.0;
	self->is.side[2 * axle + side] = isfinite (side_force) ? CLAMP (side_force, -1e8, 1e8) : 0.0;
	self->is.speed[2 * axle + side] = isfinite (speed) ? CLAMP (speed, -500.0, 500.0) : 0.0;
	return TRUE;
}

gboolean
lrg_tire_air_fill (LrgTireAir *self,
                   guint       axle,
                   guint       side,
                   gdouble     kpa)
{
	const guint i = 2 * axle + side;

	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side) || !is_from (kpa, 0.0, MOST) || (self->flags[i] & (IS_OFF | IS_TORN)) != 0)
		return FALSE;
	self->is.air[i] = get_air_at (self, i, kpa * 1e3 + self->is.around);
	return TRUE;
}

gboolean
lrg_tire_air_set_temperature (LrgTireAir *self,
                              guint       axle,
                              guint       side,
                              gdouble     celsius)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side) || !is_from (celsius, COLDEST - ZERO, HOTTEST - ZERO))
		return FALSE;
	self->is.kelvin[2 * axle + side] = CLAMP (celsius + ZERO, COLDEST, HOTTEST);
	return TRUE;
}

gboolean
lrg_tire_air_set_target (LrgTireAir *self,
                         guint       axle,
                         gint        side,
                         gdouble     kpa)
{
	gint k;

	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (axle >= self->spec.n_axles || side < -1 || side > 1 || !(kpa <= MOST))
		return FALSE;
	for (k = 0; k < 2; k++)
	{
		const guint i = 2 * axle + (guint) k;

		if (side >= 0 && k != side)
			continue;
		self->is.target[i] = kpa < 0.0 ? -1.0 : kpa;
		if (kpa < 0.0)
			self->flags[i] &= (guint8) ~IS_BUSY;
		else
			self->flags[i] |= IS_BUSY;
	}
	return TRUE;
}

gdouble
lrg_tire_air_get_target (LrgTireAir *self,
                         guint       axle,
                         guint       side)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), -1.0);

	return is_there (self, axle, side) ? self->is.target[2 * axle + side] : -1.0;
}

gboolean
lrg_tire_air_set_valve (LrgTireAir *self,
                        guint       axle,
                        guint       side,
                        gboolean    open)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side))
		return FALSE;
	if (open)
		self->flags[2 * axle + side] |= IS_OPEN;
	else
		self->flags[2 * axle + side] &= (guint8) ~IS_OPEN;
	return TRUE;
}

gboolean
lrg_tire_air_set_hole (LrgTireAir *self,
                       guint       axle,
                       guint       side,
                       gdouble     area)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side) || !is_from (area, 0.0, 1e4) || (self->flags[2 * axle + side] & IS_TORN) != 0)
		return FALSE;
	self->is.hole[2 * axle + side] = area * 1e-6;
	return TRUE;
}

gdouble
lrg_tire_air_get_hole (LrgTireAir *self,
                       guint       axle,
                       guint       side)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), 0.0);

	return is_there (self, axle, side) ? self->is.hole[2 * axle + side] * 1e6 : 0.0;
}

gdouble
lrg_tire_air_get_damage (LrgTireAir *self,
                         guint       axle,
                         guint       side)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), 0.0);

	return is_there (self, axle, side) ? self->is.damage[2 * axle + side] : 0.0;
}

gboolean
lrg_tire_air_burst (LrgTireAir *self,
                    guint       axle,
                    guint       side)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side) || (self->flags[2 * axle + side] & IS_TORN) != 0)
		return FALSE;
	tear (self, 2 * axle + side);
	g_signal_emit (self, signals[SIGNAL_BANG], 0, axle, side);
	return TRUE;
}

gboolean
lrg_tire_air_reseat (LrgTireAir *self,
                     guint       axle,
                     guint       side)
{
	const guint i = 2 * axle + side;

	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side) || (self->flags[i] & IS_OFF) == 0 || (self->flags[i] & IS_TORN) != 0)
		return FALSE;
	self->flags[i] &= (guint8) ~IS_OFF;
	self->is.air[i] = get_air_at (self, i, self->is.around);
	return TRUE;
}

gboolean
lrg_tire_air_replace (LrgTireAir *self,
                      guint       axle,
                      guint       side)
{
	g_return_val_if_fail (LRG_IS_TIRE_AIR (self), FALSE);

	if (!is_there (self, axle, side))
		return FALSE;
	renew (self, 2 * axle + side);
	return TRUE;
}

void
lrg_tire_air_repair (LrgTireAir *self)
{
	guint i;

	g_return_if_fail (LRG_IS_TIRE_AIR (self));

	for (i = 0; i < TIRES; i++)
	{
		renew (self, i);
		self->is.target[i] = -1.0;
	}
	self->pumping = FALSE;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

static const gchar *
lrg_tire_air_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "tire-air";
}

static void
lrg_tire_air_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgTireAir    *self = LRG_TIRE_AIR (stateful);
	const gdouble *numbers = (const gdouble *) &self->is;
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.n_axles);
	lrg_state_buffer_write_boolean (buffer, self->pumping);
	lrg_state_buffer_write_uint32 (buffer, self->bangs);
	for (i = 0; i < TIRES; i++)
		lrg_state_buffer_write_uint8 (buffer, self->flags[i]);
	for (i = 0; i < N_NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, numbers[i]);
}

static gboolean
are_from (const gdouble *list,
          gdouble        least,
          gdouble        most)
{
	guint i;

	for (i = 0; i < TIRES; i++)
		if (!is_from (list[i], least, most))
			return FALSE;
	return TRUE;
}

static gboolean
lrg_tire_air_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	LrgTireAir    *self = LRG_TIRE_AIR (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	const guint    axles = lrg_state_buffer_read_uint8 (buffer);
	const gboolean pumping = lrg_state_buffer_read_boolean (buffer);
	const guint32  bangs = lrg_state_buffer_read_uint32 (buffer);
	guint8         flags[TIRES];
	Numbers        is;
	gdouble       *numbers = (gdouble *) &is;
	gboolean       sane = TRUE;
	guint          i;

	for (i = 0; i < TIRES; i++)
	{
		flags[i] = lrg_state_buffer_read_uint8 (buffer);
		sane = sane && flags[i] <= IS_ALL;
	}
	for (i = 0; i < N_NUMBERS; i++)
		numbers[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = sane && version == STATE_VERSION && axles == self->spec.n_axles && are_from (is.kelvin, COLDEST, HOTTEST) && are_from (is.hole, 0.0, 0.0101) &&
	       are_from (is.damage, 0.0, 1.0) && are_from (is.target, -1.0, MOST) && are_from (is.load, 0.0, 1e8) && are_from (is.side, -1e8, 1e8) &&
	       are_from (is.speed, -500.0, 500.0) && are_from (is.leaving, 0.0, 1e9) && is_from (is.outside, COLDEST, 400.0) && is_from (is.around, 100.0, 1e7);
	/* no more air than could be pumped in: the most, and that of the deepest dive */
	for (i = 0; i < TIRES && sane; i++)
		sane = is_from (is.air[i], 0.0, 4e7 * self->spec.volume[i / 2] / (LRG_AIR_GAS * COLDEST));
	if (!sane)
	{
		g_set_error (error, LRG_TIRE_AIR_ERROR, LRG_TIRE_AIR_ERROR_STATE, "The state of tires is damaged, of others, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->is = is;
	memcpy (self->flags, flags, sizeof flags);
	self->pumping = pumping;
	self->bangs = bangs;
	return TRUE;
}

static void
lrg_tire_air_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tire_air_get_state_id;
	iface->save_state = lrg_tire_air_save_state;
	iface->load_state = lrg_tire_air_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_tire_air_class_init (LrgTireAirClass *klass)
{
	/**
	 * LrgTireAir::bang:
	 * @self: the tires
	 * @axle: the number of the axle
	 * @side: 0 left, 1 right
	 *
	 * One has burst. After a step, when all is worked out.
	 *
	 * Since: 0.48
	 */
	signals[SIGNAL_BANG] = g_signal_new ("bang", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
	/**
	 * LrgTireAir::came-off:
	 * @self: the tires
	 * @axle: the number of the axle
	 * @side: 0 left, 1 right
	 *
	 * One has come off its rim.
	 *
	 * Since: 0.48
	 */
	signals[SIGNAL_CAME_OFF] = g_signal_new ("came-off", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_tire_air_init (LrgTireAir *self)
{
	(void) lrg_tire_air_spec_init (&self->spec, 2);
	self->is.outside = FILLED;
	self->is.around = AIR;
	lrg_tire_air_repair (self);
}

LrgTireAir *
lrg_tire_air_new (const LrgTireAirSpec  *spec,
                  GError               **error)
{
	LrgTireAir *self;
	guint       i;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_tire_air_spec_check (spec, error))
		return NULL;
	self = (LrgTireAir *) g_object_new (LRG_TYPE_TIRE_AIR, NULL);
	self->spec = *spec;
	/* rows that nobody uses are like the last one that somebody does */
	for (i = spec->n_axles; i < LRG_TIRE_AIR_AXLES; i++)
		self->spec.volume[i] = spec->volume[spec->n_axles - 1];
	lrg_tire_air_repair (self);
	return self;
}

void
lrg_tire_air_get_spec (LrgTireAir     *self,
                       LrgTireAirSpec *out)
{
	g_return_if_fail (LRG_IS_TIRE_AIR (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}
