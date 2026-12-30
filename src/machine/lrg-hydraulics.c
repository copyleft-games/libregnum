/* lrg-hydraulics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All pressures after a step are found together (implicit Euler).  The unknown of a line
 * is its pressure.  At a pressure and with the room that its cylinders give it there is
 * one amount of oil that fills it, more at more pressure; and a flow grows with the
 * pressure it comes from and falls with the one it goes to, whatever it goes through.  So
 * each column of the matrix is dominated by its diagonal: there is one answer, and
 * Newton's way with a line search comes to it, for any step.
 *
 * Oil is counted as m3 without pressure, which is mass by another name.  What flows is
 * taken from one line and given to the other, so none is lost.  To bring one m3 of it
 * to a pressure takes the work get_work() (the free enthalpy), and what a line has
 * stored is get_energy(): with these the books of the energy close by themselves, and
 * what an implicit step loses is heat and never less than nothing.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-hydraulics.h"

#define STATE_VERSION 1
#define ROUNDS        100
#define HALVINGS      5
#define STRIDES       12
#define HALVED        4                 /* times that a step is */
#define MOST_ENDS     4

#define AIR           101325.0          /* Pa: the standard atmosphere, ISO 2533 */
#define GRAVITY       9.80665           /* m/s2: the same */
#define KELVIN        273.15
/* Pa over that of the air at which oil tears: it boils far below 1 Pa, and lets its air
 * go before; how much is left is a guess */
#define TEARS         (-0.98 * AIR)
/* a torn line gives way by all of its room within 100 Pa: a number to reckon with, and
 * not one of nature.  Less would drown in the rounding of the pressure */
#define VOID_PASCAL   100.0
/* Pa, less than any line has: all of it is torn, also when a piston is well beyond its
 * end and has made more room than there should be */
#define EMPTIEST      (TEARS - 10.0 * VOID_PASCAL)
/* of a sharp edge: von Mises (1917), pi / (pi + 2) = 0.611 */
#define CONTRACTION   0.611
/* below this Reynolds number a hole's flow goes by its pressure and not by its root:
 * between 10 and 15 for sharp edges in Merritt, Hydraulic Control Systems (1967) */
#define REYNOLDS      12.0
#define LEAST_PCR     10.0              /* Pa: for large holes that would be nearly 0 */
/* Pa over TEARS below which a pump does not fill any more: a guess */
#define SUCTION       2e4
/* m/s and rad/s from which on friction is all there; below it grows: guesses */
#define SLIDES        0.005
#define TURNS         0.5
#define STOP          2e8               /* N/m of the ends of a cylinder: a guess */
#define DEAD          0.02              /* of the stroke is behind the piston at its end: a guess */
#define WARMS         1900.0            /* J/(kg K) of mineral oil near 40 C: textbooks have 1.8 to 2.1 */
#define CHECK_BAND    5e4               /* Pa: a guess */
#define PORT_AREA     1e-6              /* m2: a guess */
#define PORT_CLOSES   0.02              /* of its stroke: a guess */

#define QUARTER_PI    (0.25 * LRG_DET_PI)

typedef enum
{
	NOTHING,
	TANK,
	LINE,
	ACCUMULATOR,
	VALVE,
	SPOOL,
	MACHINE,
	CYLINDER,
	MASTER
} Which;

typedef struct
{
	Which which;
	union
	{
		LrgHydraulicTank        tank;
		LrgHydraulicLine        line;
		LrgHydraulicAccumulator accumulator;
		LrgHydraulicValve       valve;
		LrgHydraulicSpool       spool;
		LrgHydraulicMachine     machine;
		LrgHydraulicCylinder    cylinder;
		LrgHydraulicMaster      master;
	} is;
	gdouble set;              /* how far it is open; N on a master */
	gdouble at;               /* length of a cylinder, as it was said */
	gdouble speed;
	gdouble reach;            /* of a cylinder and a master: as the oil has it */
	/* of nodes */
	gdouble pressure;
	gdouble oil;              /* m3 without pressure */
	gdouble air;
	gdouble hole;             /* m2 */
	gdouble leaked;           /* m3 */
	gdouble guess;            /* what the last try came to */
	LrgHydraulicReading now;
	/* not saved */
	guint   place;            /* among the nodes */
	guint   master;           /* that presses into it, a part; 0: none */
	gdouble most;             /* m3 that can ever be in it */
} Part;

typedef enum
{
	HOLE,
	THIN,                     /* laminar */
	PORT,                     /* of a master */
	TURNING
} DuctKind;

/* A way that oil takes. */
typedef struct
{
	DuctKind kind;
	guint    part;
	guint    from;            /* places of nodes */
	guint    to;              /* n: out into the air */
	gboolean one_way;
	gdouble  k;               /* m3/s for each root of a Pa, or for each Pa */
	gdouble  pcr;
	gdouble  opens;
	gdouble  band;            /* 0: always open */
	gdouble  flow;
	gdouble  by_from;
	gdouble  by_to;
	/* of a machine: how much of its displacement it turns with, and how much of that is
	 * filled */
	gdouble  turned;
	gdouble  turned_more;
	gdouble  share;
	gdouble  share_from;
	gdouble  share_to;
} Duct;

struct _LrgHydraulics
{
	GObject             parent_instance;

	LrgHydraulicOil     oil;
	LrgHydraulicHeating heating;
	GArray             *parts;     /* Part; the first is never used */
	guint               nodes[LRG_HYDRAULICS_MOST_NODES];
	guint               n_nodes;
	LrgHydraulicsLedger ledger;
	gdouble             base;      /* J that were stored when parts were added */
	gdouble             turnover;  /* J that ever went anywhere */
	gboolean            guessed;

	/* what a step works with */
	Duct               *ducts;
	guint               n_ducts;
	guint               room;
	gdouble            *matrix;    /* n by n, by rows */
	gdouble             p[LRG_HYDRAULICS_MOST_NODES];
	gdouble             room_now[LRG_HYDRAULICS_MOST_NODES];   /* m3 at the end of the step */
	gdouble             need[LRG_HYDRAULICS_MOST_NODES];
	gdouble             slope[LRG_HYDRAULICS_MOST_NODES];
	gdouble             dense[LRG_HYDRAULICS_MOST_NODES];      /* e^(p / B) */
	gdouble             has[LRG_HYDRAULICS_MOST_NODES];        /* 0: empty .. 1 */
	gdouble             has_slope[LRG_HYDRAULICS_MOST_NODES];
	gdouble             off[LRG_HYDRAULICS_MOST_NODES];
	gdouble             net[LRG_HYDRAULICS_MOST_NODES];        /* m3/s into it */
};

#define PART(self, i) (&g_array_index ((self)->parts, Part, (i)))
#define NODE(self, i) PART (self, (self)->nodes[i])

static void lrg_hydraulics_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHydraulics, lrg_hydraulics, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_hydraulics_stateful_init))

G_DEFINE_QUARK (lrg-hydraulics-error-quark, lrg_hydraulics_error)

GType
lrg_hydraulic_oil_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HYDRAULIC_OIL_ISO_46, "LRG_HYDRAULIC_OIL_ISO_46", "iso-46" },
			{ LRG_HYDRAULIC_OIL_ISO_32, "LRG_HYDRAULIC_OIL_ISO_32", "iso-32" },
			{ LRG_HYDRAULIC_OIL_DOT_4, "LRG_HYDRAULIC_OIL_DOT_4", "dot-4" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHydraulicOilKind", values));
	}
	return type;
}

GType
lrg_hydraulic_valve_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HYDRAULIC_VALVE_ORIFICE, "LRG_HYDRAULIC_VALVE_ORIFICE", "orifice" },
			{ LRG_HYDRAULIC_VALVE_CHECK, "LRG_HYDRAULIC_VALVE_CHECK", "check" },
			{ LRG_HYDRAULIC_VALVE_RELIEF, "LRG_HYDRAULIC_VALVE_RELIEF", "relief" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHydraulicValveKind", values));
	}
	return type;
}

/* ==========================================================================
 * What can be
 * ========================================================================== */

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

static gboolean
is_none_or (gdouble value,
            gdouble least,
            gdouble most)
{
	return value == 0.0 || is_from (value, least, most);
}

#define MOST_PRESSURE 2e9
#define MOST_ROOM     100.0
#define LEAST_ROOM    1e-7
#define MOST_LEAK     1e-6

static gboolean
is_leak (gdouble leak)
{
	return is_from (leak, 0.0, MOST_LEAK);
}

static gboolean
is_oil_sane (const LrgHydraulicOil *oil)
{
	return is_from (oil->density, 100.0, 20000.0) && is_from (oil->bulk_modulus, 1e7, 1e11) && is_from (oil->viscosity_40, 1e-7, 0.1) &&
	       is_from (oil->viscosity_100, 1e-7, 0.1) && oil->viscosity_100 <= oil->viscosity_40;
}

static gboolean
is_tank_sane (const LrgHydraulicTank *tank)
{
	return is_from (tank->area, 1e-5, 100.0) && is_from (tank->oil, 0.0, MOST_ROOM);
}

static gboolean
is_line_sane (const LrgHydraulicLine *line)
{
	return is_from (line->volume, LEAST_ROOM, MOST_ROOM) && is_from (line->give, 0.0, 1e-6) && is_from (line->pressure, 0.0, MOST_PRESSURE);
}

static gboolean
is_accumulator_sane (const LrgHydraulicAccumulator *accumulator)
{
	return is_from (accumulator->volume, LEAST_ROOM, MOST_ROOM) && is_from (accumulator->gas, LEAST_ROOM, MOST_ROOM) &&
	       is_from (accumulator->precharge, 0.0, MOST_PRESSURE) && is_from (accumulator->pressure, 0.0, MOST_PRESSURE);
}

static gboolean
is_valve_sane (const LrgHydraulicValve *valve)
{
	return (guint) valve->kind <= LRG_HYDRAULIC_VALVE_RELIEF && is_from (valve->area, 0.0, 0.1) && is_from (valve->opens, 0.0, MOST_PRESSURE) &&
	       is_none_or (valve->band, 1.0, MOST_PRESSURE);
}

static gboolean
is_spool_sane (const LrgHydraulicSpool *spool)
{
	return is_from (spool->area, 0.0, 0.1) && is_from (spool->back, 0.0, 0.1) && is_from (spool->lap, 0.0, 0.9) && is_leak (spool->leak);
}

static gboolean
is_machine_sane (const LrgHydraulicMachine *machine)
{
	return is_from (machine->displacement, 1e-10, 1.0) && is_none_or (machine->efficiency, 0.01, 1.0) && is_leak (machine->leak) &&
	       is_none_or (machine->cut_off, 1e3, MOST_PRESSURE) && is_none_or (machine->band, 1.0, MOST_PRESSURE) && is_none_or (machine->most, 1e-6, 1e9);
}

static gboolean
is_cylinder_sane (const LrgHydraulicCylinder *cylinder)
{
	return is_from (cylinder->bore, 1e-4, 10.0) && is_from (cylinder->rod, 0.0, 10.0) && cylinder->rod < cylinder->bore &&
	       is_from (cylinder->stroke, 1e-4, 100.0) && is_from (cylinder->length, 0.0, cylinder->stroke) && is_from (cylinder->friction, 0.0, 1e9) &&
	       is_leak (cylinder->leak) && is_none_or (cylinder->stop, 1.0, 1e12);
}

static gboolean
is_master_sane (const LrgHydraulicMaster *master)
{
	return is_from (master->bore, 1e-4, 1.0) && is_from (master->stroke, 1e-4, 10.0) && is_from (master->spring, 1.0, 1e9) &&
	       is_from (master->port, 0.0, 0.1);
}

static gboolean
is_heating_sane (const LrgHydraulicHeating *heating)
{
	return is_from (heating->celsius, -60.0, 400.0) && is_from (heating->ambient, -60.0, 400.0) && is_from (heating->metal, 0.0, 1e12) &&
	       is_from (heating->cooler, 0.0, 1e12);
}

/* ==========================================================================
 * Oil
 * ========================================================================== */

gboolean
lrg_hydraulic_oil_init (LrgHydraulicOil     *oil,
                        LrgHydraulicOilKind  kind)
{
	g_return_val_if_fail (oil != NULL, FALSE);

	memset (oil, 0, sizeof *oil);
	/* the viscosities at 40 C are those of the classes of ISO 3448; the others are as
	 * data sheets of such oils have them.  Textbooks have 1.4 to 1.9 GPa for the bulk
	 * modulus of mineral oil without air */
	switch (kind)
	{
	case LRG_HYDRAULIC_OIL_ISO_46:
		oil->density = 870.0;
		oil->bulk_modulus = 1.6e9;
		oil->viscosity_40 = 46e-6;
		oil->viscosity_100 = 6.8e-6;
		return TRUE;
	case LRG_HYDRAULIC_OIL_ISO_32:
		oil->density = 865.0;
		oil->bulk_modulus = 1.6e9;
		oil->viscosity_40 = 32e-6;
		oil->viscosity_100 = 5.4e-6;
		return TRUE;
	case LRG_HYDRAULIC_OIL_DOT_4:
		/* FMVSS 116 asks for 1.5 mm2/s at 100 C at least; the others are guesses near
		 * what glycol ethers have */
		oil->density = 1060.0;
		oil->bulk_modulus = 1.9e9;
		oil->viscosity_40 = 7.5e-6;
		oil->viscosity_100 = 2.2e-6;
		return TRUE;
	default:
		return FALSE;
	}
}

gdouble
lrg_hydraulic_oil_get_viscosity (const LrgHydraulicOil *oil,
                                 gdouble                celsius)
{
	gdouble cold;
	gdouble hot;
	gdouble t_cold;
	gdouble t_hot;
	gdouble share;

	g_return_val_if_fail (oil != NULL, 0.0);

	if (!is_oil_sane (oil) || !is_from (celsius, -60.0, 400.0))
		return 0.0;
	if (celsius == 40.0)
		return oil->viscosity_40;
	/* log log (v + 0.7) is a line over log T, v in mm2/s */
	cold = lrg_det_log (lrg_det_log (oil->viscosity_40 * 1e6 + 0.7));
	hot = lrg_det_log (lrg_det_log (oil->viscosity_100 * 1e6 + 0.7));
	t_cold = lrg_det_log (KELVIN + 40.0);
	t_hot = lrg_det_log (KELVIN + 100.0);
	share = (lrg_det_log (KELVIN + celsius) - t_cold) / (t_hot - t_cold);
	return MAX (lrg_det_exp (lrg_det_exp (cold + share * (hot - cold))) - 0.7, 0.01) * 1e-6;
}

/* J that one m3 takes to be brought to @p: the free enthalpy of oil with a constant bulk
 * modulus. */
static gdouble
get_work (gdouble bulk,
          gdouble p)
{
	return -bulk * lrg_det_expm1 (-p / bulk);
}

/* J that one m3 at @p has stored. */
static gdouble
get_pressed (gdouble bulk,
             gdouble p)
{
	const gdouble x = p / bulk;
	gdouble       term;
	gdouble       sum = 0.0;
	gint          k;

	if (!(fabs (x) < 0.05))
		return bulk * (1.0 - (1.0 + x) * lrg_det_exp (-x));
	/* the same without a small difference of large numbers: the sum of
	 * (-x)^k (k - 1) / k! from 2 on */
	term = -x;
	for (k = 2; k <= 11; k++)
	{
		term = term * -x / (gdouble) k;
		sum += term * (gdouble) (k - 1);
	}
	return bulk * sum;
}

/* ==========================================================================
 * Nodes
 * ========================================================================== */

static gboolean
is_node (const Part *part)
{
	return part->which == TANK || part->which == LINE || part->which == ACCUMULATOR;
}

/* m3 for each Pa at the bottom of a tank */
static gdouble
get_tank_slope (LrgHydraulics *self,
                const Part    *part)
{
	return part->is.tank.area / (self->oil.density * GRAVITY);
}

static gdouble
get_volume (const Part *part)
{
	return part->which == ACCUMULATOR ? part->is.accumulator.volume : part->is.line.volume;
}

/* How far a master is in when its line has @p. */
static gdouble
get_travel (const Part *master,
            gdouble     p,
            gdouble    *slope)
{
	const LrgHydraulicMaster *is = &master->is.master;
	const gdouble             area = QUARTER_PI * is->bore * is->bore;
	const gdouble             x = (master->set - p * area) / is->spring;

	if (slope != NULL)
		*slope = x > 0.0 && x < is->stroke ? -area / is->spring : 0.0;
	return CLAMP (x, 0.0, is->stroke);
}

/* m3 of the bubbles of one m3 of air; below TEARS it goes on in a line. */
static gdouble
get_bubbles (gdouble  p,
             gdouble *slope)
{
	const gdouble at = MAX (p, TEARS);
	const gdouble all = AIR + at;

	*slope = -AIR / (all * all);
	return AIR / all + *slope * (p - at);
}

/* m3 of oil, as without pressure, that fills @room m3 of a node at @p.  @room is that of
 * the line and its cylinders; that of a master, which hangs on @p, is not in it. */
static gdouble
get_need (LrgHydraulics *self,
          const Part    *part,
          gdouble        room,
          gdouble        p,
          gdouble       *slope,
          gdouble       *dense)
{
	gdouble free_slope = 0.0;
	gdouble grow;

	if (part->which == TANK)
	{
		*slope = get_tank_slope (self, part);
		*dense = 1.0;
		return *slope * p;
	}
	if (part->which == LINE && p > 0.0)
	{
		room += part->is.line.give * p;
		free_slope += part->is.line.give;
	}
	if (part->which == ACCUMULATOR && p > part->is.accumulator.precharge)
	{
		const gdouble left = part->is.accumulator.gas * (part->is.accumulator.precharge + AIR) / (p + AIR);

		room += part->is.accumulator.gas - left;
		free_slope += left / (p + AIR);
	}
	if (part->master != 0)
	{
		const Part   *master = PART (self, part->master);
		const gdouble area = QUARTER_PI * master->is.master.bore * master->is.master.bore;
		gdouble       by;

		room += area * (master->is.master.stroke - get_travel (master, p, &by));
		free_slope -= area * by;
	}
	if (part->air > 0.0)
	{
		gdouble by;

		room -= part->air * get_bubbles (p, &by);
		free_slope -= part->air * by;
	}
	if (p < TEARS)
	{
		room -= part->most * (TEARS - p) / VOID_PASCAL;
		free_slope += part->most / VOID_PASCAL;
	}
	grow = lrg_det_exp (p / self->oil.bulk_modulus);
	*dense = grow;
	*slope = grow * (free_slope + room / self->oil.bulk_modulus);
	return room * grow;
}

/* J that are stored in it, without the spring of a master. */
static gdouble
get_energy (LrgHydraulics *self,
            const Part    *part)
{
	const gdouble p = part->pressure;
	const gdouble bulk = self->oil.bulk_modulus;
	gdouble       sum;

	if (part->which == TANK)
		/* the sum of get_work() over what lies on each other */
		return get_tank_slope (self, part) * p * p * (0.5 - p / bulk * (1.0 / 6.0 - p / bulk / 24.0));
	sum = part->oil * get_pressed (bulk, p);
	if (part->which == LINE && p > 0.0)
		sum += 0.5 * part->is.line.give * p * p;
	if (part->which == ACCUMULATOR && p > part->is.accumulator.precharge)
	{
		const gdouble first = part->is.accumulator.precharge + AIR;
		const gdouble now = p + AIR;

		/* of a gas that keeps its warmth */
		sum += part->is.accumulator.gas * first * (lrg_det_log (now / first) + AIR / now - AIR / first);
	}
	if (part->air > 0.0)
	{
		const gdouble at = MAX (p, TEARS);
		gdouble       by;

		(void) get_bubbles (p, &by);
		sum += part->air * (AIR * (lrg_det_log ((AIR + at) / AIR) + AIR / (AIR + at) - 1.0) - 0.5 * by * (p - at) * (p + at));
	}
	if (p < TEARS)
		sum += 0.5 * part->most / VOID_PASCAL * (p - TEARS) * (p + TEARS);
	return sum;
}

/* ==========================================================================
 * Cylinders
 * ========================================================================== */

/* m that a side is long when the piston is @y from its end.  Beyond the end it gets
 * shorter ever more slowly and never comes to nothing. */
static gdouble
get_side (gdouble  stroke,
          gdouble  y,
          gdouble *slope)
{
	const gdouble half = 0.5 * DEAD * stroke;

	if (y >= -half)
	{
		*slope = 1.0;
		return y + 2.0 * half;
	}
	*slope = half * half / (y * y);
	return half * half / -y;
}

static gdouble
get_area (const LrgHydraulicCylinder *is,
          gboolean                    second)
{
	return QUARTER_PI * (is->bore * is->bore - (second ? is->rod * is->rod : 0.0));
}

static gdouble
get_stop (const LrgHydraulicCylinder *is)
{
	return is->stop > 0.0 ? is->stop : STOP;
}

/* m that it is beyond an end, with the sign of that */
static gdouble
get_beyond (const LrgHydraulicCylinder *is,
            gdouble                     reach)
{
	return reach < 0.0 ? reach : reach > is->stroke ? reach - is->stroke : 0.0;
}

static gdouble
get_spring_energy (const Part *part)
{
	gdouble at;

	if (part->which == MASTER)
		return 0.5 * part->is.master.spring * part->reach * part->reach;
	if (part->which != CYLINDER)
		return 0.0;
	at = get_beyond (&part->is.cylinder, part->reach);
	return 0.5 * get_stop (&part->is.cylinder) * at * at;
}

static gdouble
get_all_energy (LrgHydraulics *self)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 1; i < self->parts->len; i++)
		sum += is_node (PART (self, i)) ? get_energy (self, PART (self, i)) : get_spring_energy (PART (self, i));
	return sum;
}

/* The m3 of all nodes without those of masters, with the cylinders as they are or as
 * they will be in @seconds. */
static void
find_rooms (LrgHydraulics *self,
            gboolean       then,
            gdouble        seconds,
            gdouble       *out)
{
	guint i;

	for (i = 0; i < self->n_nodes; i++)
		out[i] = NODE (self, i)->which == TANK ? 0.0 : get_volume (NODE (self, i));
	for (i = 1; i < self->parts->len; i++)
	{
		const Part                 *part = PART (self, i);
		const LrgHydraulicCylinder *is = &part->is.cylinder;
		gdouble                     reach;
		gdouble                     by;

		if (part->which != CYLINDER)
			continue;
		reach = then ? part->at + part->speed * seconds : part->reach;
		out[PART (self, is->a)->place] += get_area (is, FALSE) * get_side (is->stroke, reach, &by);
		if (is->b != 0)
			out[PART (self, is->b)->place] += get_area (is, TRUE) * get_side (is->stroke, is->stroke - reach, &by);
	}
}

static guint list_ends (Part   *part,
                        guint **out);

/* What hangs on the parts and is not saved. */
static void
find_places (LrgHydraulics *self)
{
	guint  joined[LRG_HYDRAULICS_MOST_NODES];
	guint *ends[MOST_ENDS];
	guint  n;
	guint  i;
	guint  k;

	self->n_nodes = 0;
	for (i = 1; i < self->parts->len; i++)
	{
		Part *part = PART (self, i);

		if (!is_node (part))
			continue;
		part->place = self->n_nodes;
		joined[self->n_nodes] = 0;
		part->master = 0;
		part->most = part->which == TANK ? 0.0 : get_volume (part) + (part->which == ACCUMULATOR ? part->is.accumulator.gas : 0.0);
		self->nodes[self->n_nodes++] = i;
	}
	/* those with the most joints come last, the tank and the line of the pump: then most
	 * of the matrix stays empty */
	for (i = 1; i < self->parts->len; i++)
	{
		n = list_ends (PART (self, i), ends);
		for (k = 0; k < n; k++)
			if (*ends[k] != 0)
				joined[PART (self, *ends[k])->place]++;
	}
	for (i = 1; i < self->n_nodes; i++)
	{
		const guint node = self->nodes[i];
		const guint all = joined[i];

		for (k = i; k > 0 && joined[k - 1] > all; k--)
		{
			self->nodes[k] = self->nodes[k - 1];
			joined[k] = joined[k - 1];
		}
		self->nodes[k] = node;
		joined[k] = all;
	}
	for (i = 0; i < self->n_nodes; i++)
		NODE (self, i)->place = i;
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);

		if (part->which == CYLINDER)
		{
			const LrgHydraulicCylinder *is = &part->is.cylinder;

			PART (self, is->a)->most += get_area (is, FALSE) * is->stroke * (1.0 + DEAD);
			if (is->b != 0)
				PART (self, is->b)->most += get_area (is, TRUE) * is->stroke * (1.0 + DEAD);
		}
		else if (part->which == MASTER)
		{
			PART (self, part->is.master.line)->master = i;
			PART (self, part->is.master.line)->most += QUARTER_PI * part->is.master.bore * part->is.master.bore * part->is.master.stroke;
		}
	}
}

/* Finds the pressure of a node by the oil that is in it. */
static void
settle (LrgHydraulics *self,
        guint          place)
{
	Part   *part = NODE (self, place);
	gdouble rooms[LRG_HYDRAULICS_MOST_NODES];
	gdouble low = EMPTIEST;
	gdouble high = 30.0 * self->oil.bulk_modulus;
	gdouble slope;
	gdouble dense;
	guint   k;

	if (part->which == TANK)
	{
		part->pressure = part->oil / get_tank_slope (self, part);
		return;
	}
	find_rooms (self, FALSE, 0.0, rooms);
	/* halves, until no number is in between */
	for (k = 0; k < 200; k++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (middle <= low || middle >= high)
			break;
		if (get_need (self, part, rooms[place], middle, &slope, &dense) < part->oil)
			low = middle;
		else
			high = middle;
	}
	part->pressure = 0.5 * (low + high);
	/* a master stands where it is at that pressure */
	if (part->master != 0)
		PART (self, part->master)->reach = get_travel (PART (self, part->master), part->pressure, NULL);
}

/* ==========================================================================
 * Building
 * ========================================================================== */

/* A new one, or NULL. */
static Part *
make (LrgHydraulics  *self,
      Which           which,
      guint          *out_id,
      GError        **error)
{
	const gboolean node = which == TANK || which == LINE || which == ACCUMULATOR;
	Part          *part;

	if (self->parts->len > LRG_HYDRAULICS_MOST || (node && self->n_nodes >= LRG_HYDRAULICS_MOST_NODES))
	{
		g_set_error (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_FULL, "There are %d parts in the circuit already, or %d nodes",
		             LRG_HYDRAULICS_MOST, LRG_HYDRAULICS_MOST_NODES);
		return NULL;
	}
	*out_id = self->parts->len;
	g_array_set_size (self->parts, self->parts->len + 1);
	part = PART (self, *out_id);
	memset (part, 0, sizeof *part);
	part->which = which;
	self->guessed = FALSE;
	return part;
}

static void
refuse (GError      **error,
        const gchar  *what)
{
	g_set_error (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_VALUE, "There can be no such %s", what);
}

static gboolean
has_node (LrgHydraulics *self,
          guint          id)
{
	return id != 0 && id < self->parts->len && is_node (PART (self, id));
}

/* a node with a pressure of its own */
static gboolean
has_line (LrgHydraulics *self,
          guint          id)
{
	return has_node (self, id) && PART (self, id)->which != TANK;
}

static gboolean
has_ends (LrgHydraulics *self,
          const Part    *part)
{
	const LrgHydraulicSpool *spool = &part->is.spool;

	switch (part->which)
	{
	case VALVE:
		return has_node (self, part->is.valve.from) && has_node (self, part->is.valve.to) && part->is.valve.from != part->is.valve.to;
	case SPOOL:
		return has_node (self, spool->pump) && has_node (self, spool->tank) && has_line (self, spool->a) && (spool->b == 0 || has_line (self, spool->b)) &&
		       spool->pump != spool->tank && spool->a != spool->pump && spool->a != spool->tank && spool->b != spool->pump && spool->b != spool->tank &&
		       spool->a != spool->b;
	case MACHINE:
		return has_node (self, part->is.machine.from) && has_node (self, part->is.machine.to) && part->is.machine.from != part->is.machine.to;
	case CYLINDER:
		return has_line (self, part->is.cylinder.a) && (part->is.cylinder.b == 0 || has_line (self, part->is.cylinder.b)) &&
		       part->is.cylinder.a != part->is.cylinder.b;
	case MASTER:
		return has_line (self, part->is.master.line) && (part->is.master.tank == 0 ||
		       (has_node (self, part->is.master.tank) && PART (self, part->is.master.tank)->which == TANK));
	case NOTHING:
	case TANK:
	case LINE:
	case ACCUMULATOR:
	default:
		return TRUE;
	}
}

static guint
refuse_ends (GError      **error,
             const gchar  *what)
{
	g_set_error (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_END,
	             "A %s needs tanks, lines or accumulators that are there, and not one of them twice", what);
	return 0;
}

/* Fills @room more m3 of a node at the pressure that it has. */
static void
fill (LrgHydraulics *self,
      guint          id,
      gdouble        room)
{
	Part         *part = PART (self, id);
	const gdouble oil = room * lrg_det_exp (part->pressure / self->oil.bulk_modulus);

	part->oil += oil;
	self->ledger.added += oil;
	settle (self, part->place);
}

static guint
add_node (LrgHydraulics *self,
          Part          *part,
          guint          id,
          gdouble        pressure)
{
	gdouble slope;
	gdouble dense;

	find_places (self);
	part->pressure = pressure;
	part->oil = get_need (self, part, part->which == TANK ? 0.0 : get_volume (part), pressure, &slope, &dense);
	part->now.pressure = pressure;
	part->now.oil = part->oil;
	self->ledger.added += part->oil;
	self->base += get_energy (self, part);
	return id;
}

gboolean
lrg_hydraulics_set_oil (LrgHydraulics         *self,
                        const LrgHydraulicOil *oil)
{
	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);
	g_return_val_if_fail (oil != NULL, FALSE);

	if (!is_oil_sane (oil) || self->parts->len > 1)
		return FALSE;
	self->oil = *oil;
	return TRUE;
}

void
lrg_hydraulics_get_oil (LrgHydraulics   *self,
                        LrgHydraulicOil *out)
{
	g_return_if_fail (LRG_IS_HYDRAULICS (self));
	g_return_if_fail (out != NULL);

	*out = self->oil;
}

guint
lrg_hydraulics_add_tank (LrgHydraulics           *self,
                         const LrgHydraulicTank  *tank,
                         GError                 **error)
{
	Part *part;
	guint id;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (tank != NULL, 0);

	if (!is_tank_sane (tank))
	{
		refuse (error, "tank");
		return 0;
	}
	part = make (self, TANK, &id, error);
	if (part == NULL)
		return 0;
	part->is.tank = *tank;
	return add_node (self, part, id, tank->oil / get_tank_slope (self, part));
}

guint
lrg_hydraulics_add_line (LrgHydraulics           *self,
                         const LrgHydraulicLine  *line,
                         GError                 **error)
{
	Part *part;
	guint id;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (line != NULL, 0);

	if (!is_line_sane (line))
	{
		refuse (error, "line");
		return 0;
	}
	part = make (self, LINE, &id, error);
	if (part == NULL)
		return 0;
	part->is.line = *line;
	return add_node (self, part, id, line->pressure);
}

guint
lrg_hydraulics_add_accumulator (LrgHydraulics                  *self,
                                const LrgHydraulicAccumulator  *accumulator,
                                GError                        **error)
{
	Part *part;
	guint id;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (accumulator != NULL, 0);

	if (!is_accumulator_sane (accumulator))
	{
		refuse (error, "accumulator");
		return 0;
	}
	part = make (self, ACCUMULATOR, &id, error);
	if (part == NULL)
		return 0;
	part->is.accumulator = *accumulator;
	return add_node (self, part, id, accumulator->pressure);
}

/* Adds what joins nodes; @part is a pattern of it. */
static guint
add_joint (LrgHydraulics  *self,
           const Part     *pattern,
           const gchar    *what,
           GError        **error)
{
	Part *part;
	guint id;

	if (!has_ends (self, pattern))
		return refuse_ends (error, what);
	part = make (self, pattern->which, &id, error);
	if (part == NULL)
		return 0;
	*part = *pattern;
	find_places (self);
	return id;
}

guint
lrg_hydraulics_add_valve (LrgHydraulics            *self,
                          const LrgHydraulicValve  *valve,
                          GError                  **error)
{
	Part part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (valve != NULL, 0);

	if (!is_valve_sane (valve))
	{
		refuse (error, "valve");
		return 0;
	}
	memset (&part, 0, sizeof part);
	part.which = VALVE;
	part.is.valve = *valve;
	part.set = 1.0;
	return add_joint (self, &part, "valve", error);
}

guint
lrg_hydraulics_add_spool (LrgHydraulics            *self,
                          const LrgHydraulicSpool  *spool,
                          GError                  **error)
{
	Part part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (spool != NULL, 0);

	if (!is_spool_sane (spool))
	{
		refuse (error, "spool");
		return 0;
	}
	memset (&part, 0, sizeof part);
	part.which = SPOOL;
	part.is.spool = *spool;
	part.is.spool.check = spool->check != FALSE;
	return add_joint (self, &part, "spool", error);
}

guint
lrg_hydraulics_add_machine (LrgHydraulics              *self,
                            const LrgHydraulicMachine  *machine,
                            GError                    **error)
{
	Part part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (machine != NULL, 0);

	if (!is_machine_sane (machine))
	{
		refuse (error, "pump or motor");
		return 0;
	}
	memset (&part, 0, sizeof part);
	part.which = MACHINE;
	part.is.machine = *machine;
	part.is.machine.motor = machine->motor != FALSE;
	part.set = 1.0;
	return add_joint (self, &part, "pump or motor", error);
}

guint
lrg_hydraulics_add_cylinder (LrgHydraulics               *self,
                             const LrgHydraulicCylinder  *cylinder,
                             GError                     **error)
{
	Part    part;
	gdouble before;
	gdouble by;
	guint   id;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (cylinder != NULL, 0);

	if (!is_cylinder_sane (cylinder))
	{
		refuse (error, "cylinder");
		return 0;
	}
	memset (&part, 0, sizeof part);
	part.which = CYLINDER;
	part.is.cylinder = *cylinder;
	part.at = part.reach = part.now.length = cylinder->length;
	before = get_all_energy (self);
	id = add_joint (self, &part, "cylinder", error);
	if (id == 0)
		return 0;
	fill (self, cylinder->a, get_area (cylinder, FALSE) * get_side (cylinder->stroke, cylinder->length, &by));
	if (cylinder->b != 0)
		fill (self, cylinder->b, get_area (cylinder, TRUE) * get_side (cylinder->stroke, cylinder->stroke - cylinder->length, &by));
	self->base += get_all_energy (self) - before;
	return id;
}

guint
lrg_hydraulics_add_master (LrgHydraulics             *self,
                           const LrgHydraulicMaster  *master,
                           GError                   **error)
{
	Part    part;
	gdouble before;
	guint   id;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0);
	g_return_val_if_fail (master != NULL, 0);

	if (!is_master_sane (master))
	{
		refuse (error, "master cylinder");
		return 0;
	}
	if (has_line (self, master->line) && PART (self, master->line)->master != 0)
		return refuse_ends (error, "master cylinder");
	memset (&part, 0, sizeof part);
	part.which = MASTER;
	part.is.master = *master;
	before = get_all_energy (self);
	id = add_joint (self, &part, "master cylinder", error);
	if (id == 0)
		return 0;
	fill (self, master->line, QUARTER_PI * master->bore * master->bore * master->stroke);
	self->base += get_all_energy (self) - before;
	return id;
}

/* ==========================================================================
 * Changing
 * ========================================================================== */

static Part *
find (LrgHydraulics *self,
      guint          id)
{
	return id != 0 && id < self->parts->len ? PART (self, id) : NULL;
}

gboolean
lrg_hydraulics_set_opening (LrgHydraulics *self,
                            guint          id,
                            gdouble        opening)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || (part->which != SPOOL && part->which != VALVE && part->which != MACHINE) ||
	    !is_from (opening, part->which == SPOOL ? -1.0 : 0.0, 1.0))
		return FALSE;
	part->set = opening;
	return TRUE;
}

gboolean
lrg_hydraulics_set_speed (LrgHydraulics *self,
                          guint          id,
                          gdouble        speed)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || part->which != MACHINE || !is_from (speed, -1e6, 1e6))
		return FALSE;
	part->speed = speed;
	return TRUE;
}

gboolean
lrg_hydraulics_set_cylinder (LrgHydraulics *self,
                             guint          id,
                             gdouble        length,
                             gdouble        speed)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || part->which != CYLINDER || !is_from (length, -1e3, 1e3) || !is_from (speed, -1e4, 1e4))
		return FALSE;
	part->at = length;
	part->speed = speed;
	return TRUE;
}

gboolean
lrg_hydraulics_set_force (LrgHydraulics *self,
                          guint          id,
                          gdouble        force)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || part->which != MASTER || !is_from (force, 0.0, 1e9))
		return FALSE;
	part->set = force;
	return TRUE;
}

gboolean
lrg_hydraulics_set_wear (LrgHydraulics *self,
                         guint          id,
                         gdouble        leak)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || !is_leak (leak))
		return FALSE;
	if (part->which == SPOOL)
		part->is.spool.leak = leak;
	else if (part->which == CYLINDER)
		part->is.cylinder.leak = leak;
	else if (part->which == MACHINE)
		part->is.machine.leak = leak;
	else
		return FALSE;
	return TRUE;
}

gboolean
lrg_hydraulics_set_leak (LrgHydraulics *self,
                         guint          id,
                         gdouble        area)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	part = find (self, id);
	if (part == NULL || !is_node (part) || !is_from (area, 0.0, 0.1))
		return FALSE;
	part->hole = area;
	return TRUE;
}

/* Puts oil and air into a node; the energy that comes with them was not worked for. */
static void
put (LrgHydraulics *self,
     Part          *part,
     gdouble        oil,
     gdouble        air)
{
	const gdouble before = get_all_energy (self);

	self->ledger.added += oil - part->oil;
	part->oil = oil;
	part->air = air;
	settle (self, part->place);
	part->now.oil = oil;
	part->now.pressure = part->pressure;
	self->base += get_all_energy (self) - before;
	self->guessed = FALSE;
}

gboolean
lrg_hydraulics_set_air (LrgHydraulics *self,
                        guint          id,
                        gdouble        air)
{
	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	if (!has_line (self, id) || !is_from (air, 0.0, MOST_ROOM))
		return FALSE;
	put (self, PART (self, id), PART (self, id)->oil, air);
	return TRUE;
}

gdouble
lrg_hydraulics_add_oil (LrgHydraulics *self,
                        guint          id,
                        gdouble        oil)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), 0.0);

	if (!has_node (self, id) || !is_from (oil, -MOST_ROOM, MOST_ROOM) || PART (self, id)->oil + oil > 2.0 * MOST_ROOM)
		return 0.0;
	part = PART (self, id);
	oil = MAX (oil, -part->oil);
	put (self, part, part->oil + oil, part->air);
	return oil;
}

gboolean
lrg_hydraulics_set_heating (LrgHydraulics             *self,
                            const LrgHydraulicHeating *heating)
{
	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);
	g_return_val_if_fail (heating != NULL, FALSE);

	if (!is_heating_sane (heating))
		return FALSE;
	self->heating = *heating;
	self->heating.on = heating->on != FALSE;
	return TRUE;
}

void
lrg_hydraulics_get_heating (LrgHydraulics       *self,
                            LrgHydraulicHeating *out)
{
	g_return_if_fail (LRG_IS_HYDRAULICS (self));
	g_return_if_fail (out != NULL);

	*out = self->heating;
}

/* ==========================================================================
 * Ways
 * ========================================================================== */

static Duct *
add_duct (LrgHydraulics *self,
          DuctKind       kind,
          guint          part,
          guint          from,
          guint          to)
{
	Duct *duct;

	if (self->n_ducts == self->room)
	{
		self->room = self->room == 0 ? 32 : self->room * 2;
		self->ducts = g_renew (Duct, self->ducts, self->room);
	}
	duct = &self->ducts[self->n_ducts++];
	memset (duct, 0, sizeof *duct);
	duct->kind = kind;
	duct->part = part;
	duct->from = from;
	duct->to = to;
	return duct;
}

/* A hole of @area; @viscosity says up to where its flow is slow. */
static Duct *
add_hole (LrgHydraulics *self,
          guint          part,
          guint          from,
          guint          to,
          gdouble        area,
          gdouble        viscosity)
{
	Duct   *duct;
	gdouble wide;
	gdouble slow;

	if (!(area > 0.0))
		return NULL;
	duct = add_duct (self, HOLE, part, from, to);
	wide = sqrt (area / QUARTER_PI);
	slow = REYNOLDS * viscosity / (CONTRACTION * wide);
	duct->k = CONTRACTION * area * sqrt (2.0 / self->oil.density);
	duct->pcr = CLAMP (0.5 * self->oil.density * slow * slow, LEAST_PCR, 1e8);
	return duct;
}

static void
add_thin (LrgHydraulics *self,
          guint          part,
          guint          from,
          guint          to,
          gdouble        leak)
{
	if (leak > 0.0)
		add_duct (self, THIN, part, from, to)->k = leak;
}

#define PLACE(self, id) (PART (self, id)->place)

static void
find_ducts (LrgHydraulics *self)
{
	const gdouble viscosity = self->heating.on ? lrg_hydraulic_oil_get_viscosity (&self->oil, self->heating.celsius) : self->oil.viscosity_40;
	const gdouble thin = self->oil.viscosity_40 / viscosity;
	guint         i;

	self->n_ducts = 0;
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);

		if (is_node (part))
		{
			Duct *hole = add_hole (self, i, part->place, self->n_nodes, part->hole, viscosity);

			if (hole != NULL)
				hole->one_way = TRUE;
		}
		else if (part->which == VALVE)
		{
			const LrgHydraulicValve *is = &part->is.valve;
			Duct                    *hole = add_hole (self, i, PLACE (self, is->from), PLACE (self, is->to), is->area * part->set, viscosity);

			if (hole != NULL && is->kind != LRG_HYDRAULIC_VALVE_ORIFICE)
			{
				hole->one_way = TRUE;
				hole->opens = is->opens;
				hole->band = is->band > 0.0 ? is->band : MAX (0.1 * is->opens, CHECK_BAND);
			}
		}
		else if (part->which == SPOOL)
		{
			const LrgHydraulicSpool *is = &part->is.spool;
			const gdouble            open = MAX (fabs (part->set) - is->lap, 0.0) / (1.0 - is->lap);
			const guint              fed = part->set > 0.0 ? is->a : is->b;
			const guint              other = part->set > 0.0 ? is->b : is->a;

			if (open > 0.0 && fed != 0)
			{
				Duct *hole = add_hole (self, i, PLACE (self, is->pump), PLACE (self, fed), is->area * open, viscosity);

				if (hole != NULL && is->check)
				{
					hole->one_way = TRUE;
					hole->band = CHECK_BAND;
				}
			}
			if (open > 0.0 && other != 0)
				(void) add_hole (self, i, PLACE (self, other), PLACE (self, is->tank), (is->back > 0.0 ? is->back : is->area) * open, viscosity);
			add_thin (self, i, PLACE (self, is->a), PLACE (self, is->tank), is->leak * thin);
			if (is->b != 0)
				add_thin (self, i, PLACE (self, is->b), PLACE (self, is->tank), is->leak * thin);
		}
		else if (part->which == MACHINE)
		{
			const LrgHydraulicMachine *is = &part->is.machine;

			(void) add_duct (self, TURNING, i, PLACE (self, is->from), PLACE (self, is->to));
			add_thin (self, i, PLACE (self, is->from), PLACE (self, is->to), is->leak * thin);
		}
		else if (part->which == CYLINDER)
		{
			if (part->is.cylinder.b != 0)
				add_thin (self, i, PLACE (self, part->is.cylinder.a), PLACE (self, part->is.cylinder.b), part->is.cylinder.leak * thin);
		}
		else if (part->which == MASTER && part->is.master.tank != 0)
		{
			Duct *hole = add_hole (self, i, PLACE (self, part->is.master.line), PLACE (self, part->is.master.tank),
			                       part->is.master.port > 0.0 ? part->is.master.port : PORT_AREA, viscosity);

			if (hole != NULL)
				hole->kind = PORT;
		}
	}
}

/* How much of its displacement a machine moves, and how that hangs on both pressures. */
static void
find_share (LrgHydraulics *self,
            Duct          *duct)
{
	const Part                *part = PART (self, duct->part);
	const LrgHydraulicMachine *is = &part->is.machine;
	const gboolean             back = part->speed < 0.0;
	const guint                in = back ? duct->to : duct->from;
	const gdouble              more = self->p[duct->to] - self->p[duct->from];
	gdouble                    share = part->set;
	gdouble                    by_more = 0.0;
	gdouble                    full;
	gdouble                    by_in;

	if (!is->motor && part->speed > 0.0 && more > 0.0)
	{
		if (is->most > 0.0)
		{
			const gdouble most = is->most * (is->efficiency > 0.0 ? is->efficiency : 1.0) / (is->displacement * more);

			if (most < share)
			{
				share = most;
				by_more = -most / more;
			}
		}
		if (is->cut_off > 0.0)
		{
			const gdouble band = is->band > 0.0 ? is->band : 0.05 * is->cut_off;
			const gdouble way = CLAMP ((is->cut_off - more) / band, 0.0, 1.0);
			const gdouble left = way * way * (3.0 - 2.0 * way);

			by_more = by_more * left - share * 6.0 * way * (1.0 - way) / band;
			share *= left;
		}
	}
	/* it does not fill where the oil tears, nor where there is none */
	full = 1.0;
	by_in = 0.0;
	if (part->speed != 0.0)
	{
		const gdouble pressed = CLAMP ((self->p[in] - TEARS) / SUCTION, 0.0, 1.0);

		full = pressed * self->has[in];
		by_in = pressed * self->has_slope[in] + (pressed > 0.0 && pressed < 1.0 ? self->has[in] / SUCTION : 0.0);
	}
	duct->turned = share;
	duct->turned_more = by_more;
	duct->share = share * full;
	duct->share_from = -by_more * full;
	duct->share_to = by_more * full;
	if (back)
		duct->share_to += share * by_in;
	else
		duct->share_from += share * by_in;
}

/* The flow of a duct at the pressures of the moment, and its slopes: never less than
 * nothing by the first, nor more by the second. */
static void
find_flow (LrgHydraulics *self,
           Duct          *duct)
{
	const guint n = self->n_nodes;
	gdouble     more;
	gdouble     flow;
	gdouble     slope;
	gdouble     extra = 0.0;
	guint       in;

	if (duct->kind == TURNING)
	{
		const Part   *part = PART (self, duct->part);
		const gdouble all = part->is.machine.displacement * part->speed;

		find_share (self, duct);
		duct->flow = all * duct->share;
		duct->by_from = all * duct->share_from;
		duct->by_to = all * duct->share_to;
		return;
	}
	more = self->p[duct->from] - (duct->to < n ? self->p[duct->to] : 0.0);
	duct->flow = duct->by_from = duct->by_to = 0.0;
	if (duct->one_way && !(more > duct->opens))
		return;
	if (duct->kind == THIN)
	{
		flow = duct->k * more;
		slope = duct->k;
	}
	else
	{
		/* the root of the pressure, and a line near nothing */
		const gdouble square = more * more + duct->pcr * duct->pcr;
		const gdouble root = sqrt (sqrt (square));

		flow = duct->k * more / root;
		slope = duct->k / root * (1.0 - 0.5 * more * more / square);
	}
	if (duct->band > 0.0 && more < duct->opens + duct->band)
	{
		const gdouble way = (more - duct->opens) / duct->band;
		const gdouble open = way * way * (3.0 - 2.0 * way);

		/* it begins and ends to open softly: at a corner the slopes of two lines that
		 * hang together would point nowhere */
		slope = slope * open + flow * 6.0 * way * (1.0 - way) / duct->band;
		flow *= open;
	}
	if (duct->kind == PORT)
	{
		const Part   *master = PART (self, duct->part);
		const gdouble closes = PORT_CLOSES * master->is.master.stroke;
		gdouble       by;
		const gdouble travel = get_travel (master, MAX (self->p[duct->from], self->p[duct->to]), &by);
		const gdouble open = MAX (1.0 - travel / closes, 0.0);

		if (open > 0.0)
			extra = -by / closes * flow;
		flow *= open;
		slope *= open;
	}
	/* nothing comes out of what is empty */
	in = more >= 0.0 ? duct->from : duct->to;
	duct->flow = flow * self->has[in];
	duct->by_from = slope * self->has[in];
	duct->by_to = -duct->by_from;
	if (more >= 0.0)
		duct->by_from += extra * self->has[in] + flow * self->has_slope[in];
	else
		duct->by_to += extra * self->has[in] + flow * self->has_slope[in];
}

/* ==========================================================================
 * Pressures
 * ========================================================================== */

/* How much oil fills a node at its pressure of the moment. */
static void
look_in (LrgHydraulics *self,
         guint          i)
{
	const Part *part = NODE (self, i);
	/* what the last of it is, so that it does not end at once: a guess */
	const gdouble last = part->which == TANK ? 1e-4 : 1e-3 * get_volume (part);

	self->need[i] = get_need (self, part, self->room_now[i], self->p[i], &self->slope[i], &self->dense[i]);
	self->has[i] = CLAMP (self->need[i] / last, 0.0, 1.0);
	self->has_slope[i] = self->need[i] > 0.0 && self->need[i] < last ? self->slope[i] / last : 0.0;
}

/* How much oil is missing in all nodes at the pressures of the moment, m3. */
static gdouble
look (LrgHydraulics *self,
      gdouble        seconds)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < self->n_nodes; i++)
	{
		look_in (self, i);
		self->net[i] = 0.0;
	}
	for (i = 0; i < self->n_ducts; i++)
	{
		Duct *duct = &self->ducts[i];

		find_flow (self, duct);
		self->net[duct->from] -= duct->flow;
		if (duct->to < self->n_nodes)
			self->net[duct->to] += duct->flow;
	}
	for (i = 0; i < self->n_nodes; i++)
	{
		self->off[i] = (self->need[i] - NODE (self, i)->oil) - seconds * self->net[i];
		sum += fabs (self->off[i]);
	}
	return sum;
}

/* The same of one node, and how that grows with its pressure. */
static gdouble
look_at (LrgHydraulics *self,
         guint          node,
         gdouble        seconds,
         gdouble       *slope)
{
	gdouble net = 0.0;
	guint   i;

	look_in (self, node);
	*slope = self->slope[node];
	for (i = 0; i < self->n_ducts; i++)
	{
		Duct *duct = &self->ducts[i];

		if (duct->from != node && duct->to != node)
			continue;
		find_flow (self, duct);
		net += duct->to == node ? duct->flow : -duct->flow;
		*slope += seconds * (duct->from == node ? duct->by_from : -duct->by_to);
	}
	return (self->need[node] - NODE (self, node)->oil) - seconds * net;
}

/* Finds the pressure of each node by itself, the others as they are.  What is missing in
 * all of them never gets more by that, as a node's pressure does more to itself than to
 * all others; so it leads on where the slopes point the wrong way: at the edge where a
 * valve opens or oil tears. */
static void
sweep (LrgHydraulics *self,
       gdouble        seconds)
{
	guint i;
	guint k;

	for (i = 0; i < self->n_nodes; i++)
	{
		gdouble low = EMPTIEST;
		gdouble high = 30.0 * self->oil.bulk_modulus;
		gdouble slope;
		gdouble off = look_at (self, i, seconds, &slope);
		gdouble was = HUGE_VAL;

		for (k = 0; k < 100 && off != 0.0; k++)
		{
			gdouble next = self->p[i] - off / slope;

			if (off > 0.0)
				high = self->p[i];
			else
				low = self->p[i];
			if (!(next > low && next < high) || !(fabs (off) <= 0.5 * was))
				next = 0.5 * (low + high);
			if (next <= low || next >= high)
				break;
			was = fabs (off);
			self->p[i] = next;
			off = look_at (self, i, seconds, &slope);
		}
	}
}

/* The slopes of what look() found, as L U.  Each column is dominated by its diagonal, so
 * no rows have to change places. */
static void
factorise (LrgHydraulics *self,
           gdouble        seconds)
{
	const guint n = self->n_nodes;
	gdouble    *m = self->matrix;
	guint       filled[LRG_HYDRAULICS_MOST_NODES];
	guint       n_filled;
	guint       i;
	guint       j;
	guint       k;

	memset (m, 0, n * n * sizeof *m);
	for (i = 0; i < n; i++)
		m[i * n + i] = self->slope[i];
	for (i = 0; i < self->n_ducts; i++)
	{
		const Duct *duct = &self->ducts[i];

		m[duct->from * n + duct->from] += seconds * duct->by_from;
		if (duct->to >= n)
			continue;
		m[duct->from * n + duct->to] += seconds * duct->by_to;
		m[duct->to * n + duct->from] -= seconds * duct->by_from;
		m[duct->to * n + duct->to] -= seconds * duct->by_to;
	}
	for (k = 0; k < n; k++)
	{
		n_filled = 0;
		for (j = k + 1; j < n; j++)
			if (m[k * n + j] != 0.0)
				filled[n_filled++] = j;
		for (i = k + 1; i < n; i++)
		{
			gdouble share;

			if (m[i * n + k] == 0.0)
				continue;
			share = m[i * n + k] / m[k * n + k];
			m[i * n + k] = share;
			for (j = 0; j < n_filled; j++)
				m[i * n + filled[j]] -= share * m[k * n + filled[j]];
		}
	}
}

static void
solve (const LrgHydraulics *self,
       gdouble             *x)
{
	const guint    n = self->n_nodes;
	const gdouble *m = self->matrix;
	guint          i;
	guint          k;

	for (k = 0; k < n; k++)
		if (x[k] != 0.0)
			for (i = k + 1; i < n; i++)
				x[i] -= m[i * n + k] * x[k];
	for (k = n; k-- > 0;)
	{
		if (x[k] == 0.0)
			continue;
		x[k] /= m[k * n + k];
		for (i = 0; i < k; i++)
			x[i] -= m[i * n + k] * x[k];
	}
}

/* The largest part of a node's oil that is missing. */
static gdouble
get_worst (LrgHydraulics *self)
{
	gdouble worst = 0.0;
	guint   i;

	for (i = 0; i < self->n_nodes; i++)
		worst = MAX (worst, fabs (self->off[i]) / (fabs (NODE (self, i)->oil) + self->room_now[i] + 1e-9));
	return worst;
}

/* Goes @share of the way that the slopes point from @from on.  Returns what is missing
 * there. */
static gdouble
go (LrgHydraulics *self,
    const gdouble *from,
    const gdouble *way,
    gdouble        share,
    gdouble        seconds)
{
	const gdouble most = 30.0 * self->oil.bulk_modulus;
	guint         i;

	for (i = 0; i < self->n_nodes; i++)
		self->p[i] = CLAMP (from[i] + share * way[i], EMPTIEST, most);
	return look (self, seconds);
}

/* Where the slopes point from where it is. */
static void
point (LrgHydraulics *self,
       gdouble       *from,
       gdouble       *way,
       gdouble        seconds)
{
	guint i;

	factorise (self, seconds);
	for (i = 0; i < self->n_nodes; i++)
	{
		from[i] = self->p[i];
		way[i] = -self->off[i];
	}
	solve (self, way);
}

static gboolean
find_pressures (LrgHydraulics *self,
                gdouble        seconds)
{
	const guint n = self->n_nodes;
	gdouble     from[LRG_HYDRAULICS_MOST_NODES];
	gdouble     way[LRG_HYDRAULICS_MOST_NODES];
	gdouble     best[LRG_HYDRAULICS_MOST_NODES];
	gdouble     now;
	gdouble     then;
	gboolean    swept = FALSE;
	guint       halvings = HALVINGS;
	guint       round;
	guint       i;
	guint       k;

	for (i = 0; i < n; i++)
		self->p[i] = self->guessed ? NODE (self, i)->guess : NODE (self, i)->pressure;
	now = look (self, seconds);
	for (round = 0; round < ROUNDS; round++)
	{
		gboolean better = FALSE;
		gdouble  share = 1.0;

		if (now == 0.0)
			return TRUE;
		point (self, from, way, seconds);
		if (get_worst (self) <= 1e-12)
		{
			/* one more, and then what is left is rounding */
			if (!(go (self, from, way, 1.0, seconds) < now))
				(void) go (self, from, way, 0.0, seconds);
			return TRUE;
		}
		for (k = 0; k < halvings && !better; k++)
		{
			then = go (self, from, way, share, seconds);
			/* much better: through a hole a whole step comes out on the other side, as
			 * far off as before */
			better = then < now * (1.0 - 0.2 * share);
			share *= 0.5;
		}
		if (better && k <= HALVINGS)
		{
			now = then;
			continue;
		}
		if (!better)
			then = go (self, from, way, 0.0, seconds);
		now = then;
		if (swept && get_worst (self) <= 1e-9)
			return TRUE;

		/* Oil that goes round in a ring of pumps and valves is a narrow valley with a
		 * bend: each whole step leaves it, and yet they come to its end. */
		memcpy (best, self->p, n * sizeof *best);
		for (better = FALSE, k = 0; k < STRIDES && !better; k++)
		{
			point (self, from, way, seconds);
			then = go (self, from, way, 1.0, seconds);
			better = then < 0.5 * now;
		}
		if (!better)
		{
			then = go (self, best, way, 0.0, seconds);
			sweep (self, seconds);
			swept = TRUE;
			then = look (self, seconds);
			/* where one node by itself does not get far, all go together by small steps */
			halvings = then > 0.5 * now ? 8 * HALVINGS : HALVINGS;
		}
		now = then;
	}
	return get_worst (self) <= 1e-9;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

static gdouble
get_friction (gdouble  speed,
              gdouble  slips,
              gdouble *slope)
{
	*slope = fabs (speed) < slips ? 1.0 / slips : 0.0;
	return CLAMP (speed / slips, -1.0, 1.0);
}

/* The m that one side gets longer for each m of the piston in this step: so what the oil
 * works is what the piston gets, also where the piston is beyond its end. */
static gdouble
get_push (gdouble stroke,
          gdouble before,
          gdouble after)
{
	const gdouble half = 0.5 * DEAD * stroke;
	gdouble       by;
	gdouble       was;

	if (before >= -half && after >= -half)
		return 1.0;
	was = get_side (stroke, before, &by);
	if (fabs (after - before) > 1e-9)
		return (get_side (stroke, after, &by) - was) / (after - before);
	(void) get_side (stroke, after, &by);
	return by;
}

/* What a cylinder does at the pressures that were found. */
static void
tell_cylinder (LrgHydraulics *self,
               Part          *part,
               gdouble        seconds)
{
	const LrgHydraulicCylinder *is = &part->is.cylinder;
	const guint                 a = PLACE (self, is->a);
	const guint                 b = is->b != 0 ? PLACE (self, is->b) : 0;
	const gdouble               reach = part->at + part->speed * seconds;
	const gdouble               moved = reach - part->reach;
	const gdouble               area_a = get_area (is, FALSE);
	const gdouble               area_b = is->b != 0 ? get_area (is, TRUE) : 0.0;
	const gdouble               push_a = area_a * get_push (is->stroke, part->reach, reach);
	const gdouble               push_b = area_b * get_push (is->stroke, is->stroke - part->reach, is->stroke - reach);
	const gdouble               beyond = get_beyond (is, reach);
	const gdouble               stop = -get_stop (is) * beyond;
	gdouble                     by_friction;
	const gdouble               friction = -is->friction * get_friction (moved / seconds, SLIDES, &by_friction);
	gdouble                     answer[LRG_HYDRAULICS_MOST_NODES];
	gdouble                     by;

	memset (answer, 0, self->n_nodes * sizeof *answer);
	(void) get_side (is->stroke, reach, &by);
	answer[a] = -area_a * by * self->dense[a];
	(void) get_side (is->stroke, is->stroke - reach, &by);
	if (is->b != 0)
		answer[b] = area_b * by * self->dense[b];
	solve (self, answer);

	part->now.pressure = self->p[a];
	part->now.length = reach;
	part->now.force = self->p[a] * push_a - self->p[b] * push_b + stop + friction;
	part->now.by_length = answer[a] * push_a - answer[b] * push_b - (beyond != 0.0 ? get_stop (is) : 0.0);
	part->now.by_speed = part->now.by_length * seconds - is->friction * by_friction;
	part->now.watts = part->now.force * moved / seconds;
	/* what the ends keep is not lost, and what they lose is that they take a step at
	 * the force of its end */
	part->now.heat += (-friction * moved + MAX (-stop * moved - 0.5 * get_stop (is) * beyond * beyond + get_spring_energy (part), 0.0)) / seconds;
}

static void
tell_machine (LrgHydraulics *self,
              Part          *part,
              const Duct    *duct,
              gdouble        seconds)
{
	const LrgHydraulicMachine *is = &part->is.machine;
	const gdouble              bulk = self->oil.bulk_modulus;
	const gdouble              side = is->motor ? -1.0 : 1.0;
	const gdouble              efficiency = is->efficiency > 0.0 ? is->efficiency : 1.0;
	const gdouble              lost = is->displacement * (is->motor ? 1.0 - efficiency : 1.0 / efficiency - 1.0);
	const gdouble              more = get_work (bulk, self->p[duct->to]) - get_work (bulk, self->p[duct->from]);
	gdouble                    by_friction;
	const gdouble              friction = get_friction (part->speed, TURNS, &by_friction);
	gdouble                    answer[LRG_HYDRAULICS_MOST_NODES];
	gdouble                    share = duct->share;
	gdouble                    by_more;
	gdouble                    by_share;

	memset (answer, 0, self->n_nodes * sizeof *answer);
	answer[duct->from] = -seconds * is->displacement * duct->share;
	answer[duct->to] = -answer[duct->from];
	solve (self, answer);
	by_share = duct->share_from * answer[duct->from] + duct->share_to * answer[duct->to];
	/* chambers that came empty are filled from the other side before they are pressed out:
	 * the shaft feels them as if they were full, and what fell into them is heat */
	if (more * part->speed > 0.0)
	{
		share = duct->turned;
		by_share = duct->turned_more * (answer[duct->to] - answer[duct->from]);
	}
	by_more = answer[duct->to] / self->dense[duct->to] - answer[duct->from] / self->dense[duct->from];

	part->now.pressure = self->p[duct->from] - self->p[duct->to];
	part->now.flow += duct->flow;
	part->now.force = side * is->displacement * share * more + side * lost * share * fabs (more) * friction;
	part->now.by_speed = side * is->displacement * (by_share * more + share * by_more) +
	                     side * lost * (by_share * fabs (more) * friction + share * (more < 0.0 ? -by_more : by_more) * friction +
	                                    share * fabs (more) * by_friction);
	part->now.watts = part->now.force * part->speed;
	part->now.heat += (lost * share * fabs (more) * friction + is->displacement * (share - duct->share) * more) * part->speed;
}

/* Finds what all parts do in the next step. */
static gboolean
work_out (LrgHydraulics *self,
          gdouble        seconds)
{
	const gdouble bulk = self->oil.bulk_modulus;
	gboolean      found;
	guint         i;

	find_ducts (self);
	find_rooms (self, TRUE, seconds, self->room_now);
	found = find_pressures (self, seconds);
	/* the slopes at the end, for those of the forces */
	factorise (self, seconds);
	for (i = 1; i < self->parts->len; i++)
	{
		Part         *part = PART (self, i);
		const gdouble leaked = part->leaked * self->oil.density;

		memset (&part->now, 0, sizeof part->now);
		if (is_node (part))
		{
			part->now.pressure = self->p[part->place];
			part->now.oil = part->oil + seconds * self->net[part->place];
			part->now.leaked = leaked;
		}
		else if (part->which == VALVE)
			part->now.pressure = self->p[PLACE (self, part->is.valve.from)] - self->p[PLACE (self, part->is.valve.to)];
		else if (part->which == SPOOL)
			part->now.pressure = self->p[PLACE (self, part->is.spool.a)] - (part->is.spool.b != 0 ? self->p[PLACE (self, part->is.spool.b)] : 0.0);
		else if (part->which == MASTER)
		{
			const gdouble p = self->p[PLACE (self, part->is.master.line)];
			const gdouble area = QUARTER_PI * part->is.master.bore * part->is.master.bore;
			const gdouble travel = get_travel (part, p, NULL);
			const gdouble moved = travel - part->reach;

			part->now.pressure = p;
			part->now.force = part->set;
			part->now.length = travel;
			part->now.watts = part->set * moved / seconds;
			/* what its spring does not keep: at its ends, and by the length of the step */
			part->now.heat = MAX ((part->set - p * area) * moved - 0.5 * part->is.master.spring * (travel - part->reach) * (travel + part->reach), 0.0) / seconds;
		}
	}
	for (i = 0; i < self->n_ducts; i++)
	{
		const Duct *duct = &self->ducts[i];
		Part       *part = PART (self, duct->part);

		if (duct->kind == TURNING)
		{
			tell_machine (self, part, duct, seconds);
			continue;
		}
		if (duct->to == self->n_nodes)
		{
			part->now.flow = duct->flow;
			part->now.leaked += duct->flow * seconds * self->oil.density;
			continue;
		}
		if (part->which == SPOOL)
		{
			const guint a = PLACE (self, part->is.spool.a);

			part->now.flow += duct->to == a ? duct->flow : duct->from == a ? -duct->flow : 0.0;
		}
		else
			part->now.flow += duct->flow;
		part->now.heat += duct->flow * (get_work (bulk, self->p[duct->from]) - get_work (bulk, self->p[duct->to]));
	}
	for (i = 1; i < self->parts->len; i++)
		if (PART (self, i)->which == CYLINDER)
			tell_cylinder (self, PART (self, i), seconds);
	return found;
}

/* Lets what work_out() found happen, and writes it into the books. */
static void
take (LrgHydraulics *self,
      gdouble        seconds)
{
	LrgHydraulicsLedger *ledger = &self->ledger;
	const gdouble        bulk = self->oil.bulk_modulus;
	const gdouble        before = ledger->heat;
	gdouble              rooms[LRG_HYDRAULICS_MOST_NODES];
	gdouble              oil = 0.0;
	guint                i;

	find_rooms (self, FALSE, 0.0, rooms);
	for (i = 0; i < self->n_nodes; i++)
	{
		Part         *part = NODE (self, i);
		const gdouble was = get_energy (self, part);
		const gdouble came = seconds * self->net[i];
		gdouble       wider = self->room_now[i] - rooms[i];
		gdouble       stored;
		gdouble       heat;

		if (part->master != 0)
		{
			const Part *master = PART (self, part->master);

			wider -= QUARTER_PI * master->is.master.bore * master->is.master.bore * (master->now.length - master->reach);
		}
		part->oil += came;
		part->pressure = self->p[i];
		stored = get_energy (self, part) - was;
		/* what came in and what pressed on it, less what it kept.  This is never less than
		 * nothing; if it were, lrg_hydraulics_check() would miss it */
		heat = MAX (get_work (bulk, self->p[i]) * came - self->p[i] * wider - stored, 0.0);
		part->now.heat += heat / seconds;
		ledger->stored += stored;
		oil += part->oil;
	}
	for (i = 1; i < self->parts->len; i++)
	{
		Part         *part = PART (self, i);
		const gdouble was = get_spring_energy (part);
		const gdouble work = part->now.watts * seconds;

		if (is_node (part))
		{
			const gdouble out = part->now.flow * seconds;

			part->leaked += out;
			ledger->leaked += out;
			ledger->spilled += out * get_work (bulk, part->pressure);
			self->turnover += out * fabs (part->pressure);
		}
		if (part->which == CYLINDER || part->which == MASTER)
		{
			part->reach = part->now.length;
			if (part->which == CYLINDER)
				part->at = part->reach;
			ledger->stored += get_spring_energy (part) - was;
		}
		if (part->which == MASTER || (part->which == MACHINE && !part->is.machine.motor))
			ledger->given += work;
		else
			ledger->used += work;
		ledger->heat += part->now.heat * seconds;
		self->turnover += fabs (work) + part->now.heat * seconds;
	}
	if (self->heating.on)
	{
		const gdouble all = self->heating.metal + oil * self->oil.density * WARMS + 1.0;
		const gdouble share = seconds * self->heating.cooler / all;

		self->heating.celsius = CLAMP ((self->heating.celsius + (ledger->heat - before) / all + share * self->heating.ambient) / (1.0 + share), -60.0, 400.0);
	}
}

/* Takes a step, and in halves when the whole is too much to be found. */
static gboolean
advance (LrgHydraulics *self,
         gdouble        seconds,
         guint          halved)
{
	gdouble  speeds[LRG_HYDRAULICS_MOST + 1];
	gboolean found = work_out (self, seconds);
	guint    i;

	self->guessed = FALSE;
	if (found || halved >= HALVED)
	{
		take (self, seconds);
		return found;
	}
	for (i = 1; i < self->parts->len; i++)
	{
		Part *part = PART (self, i);

		speeds[i] = part->speed;
		if (part->which != CYLINDER)
			continue;
		/* all of its way, evenly */
		part->speed = (part->at + part->speed * seconds - part->reach) / seconds;
		part->at = part->reach;
	}
	found = advance (self, 0.5 * seconds, halved + 1);
	found = advance (self, 0.5 * seconds, halved + 1) && found;
	for (i = 1; i < self->parts->len; i++)
		PART (self, i)->speed = speeds[i];
	return found;
}

static gboolean
is_step (gdouble seconds)
{
	return is_from (seconds, 1e-9, 10.0);
}

gboolean
lrg_hydraulics_try (LrgHydraulics *self,
                    gdouble        seconds)
{
	gboolean found;
	guint    i;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	if (!is_step (seconds))
		return FALSE;
	found = work_out (self, seconds);
	/* the step begins with it */
	for (i = 0; i < self->n_nodes; i++)
		NODE (self, i)->guess = self->p[i];
	self->guessed = TRUE;
	return found;
}

gboolean
lrg_hydraulics_step (LrgHydraulics *self,
                     gdouble        seconds)
{
	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	return is_step (seconds) && advance (self, seconds, 0);
}

gboolean
lrg_hydraulics_read (LrgHydraulics       *self,
                     guint                id,
                     LrgHydraulicReading *out)
{
	const Part *part;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	part = find (self, id);
	if (part != NULL)
		*out = part->now;
	return part != NULL;
}

void
lrg_hydraulics_get_ledger (LrgHydraulics       *self,
                           LrgHydraulicsLedger *out)
{
	guint i;

	g_return_if_fail (LRG_IS_HYDRAULICS (self));
	g_return_if_fail (out != NULL);

	*out = self->ledger;
	out->oil = 0.0;
	for (i = 0; i < self->n_nodes; i++)
		out->oil += NODE (self, i)->oil;
	out->leaked_mass = out->leaked * self->oil.density;
}

gboolean
lrg_hydraulics_check (LrgHydraulics *self,
                      gdouble       *oil,
                      gdouble       *energy)
{
	LrgHydraulicsLedger all;
	gdouble             no_oil;
	gdouble             no_energy;
	gdouble             now;

	g_return_val_if_fail (LRG_IS_HYDRAULICS (self), FALSE);

	lrg_hydraulics_get_ledger (self, &all);
	now = get_all_energy (self);
	no_oil = all.added - all.oil - all.leaked;
	no_energy = (all.given - all.used - all.heat - all.spilled) - (now - self->base);
	if (oil != NULL)
		*oil = no_oil;
	if (energy != NULL)
		*energy = no_energy;
	return fabs (no_oil) <= 1e-9 * (fabs (all.added) + all.oil + all.leaked) + 1e-15 &&
	       fabs (no_energy) <= 1e-9 * (self->turnover + fabs (self->base) + now) + 1e-9;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_hydraulics_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "hydraulics";
}

#define MOST_NUMBERS 40

/* The numbers of a part that are kept, one after the other. */
static guint
list_numbers (Part     *part,
              gdouble **out)
{
	guint n = 0;

	switch (part->which)
	{
	case TANK:
		out[n++] = &part->is.tank.area;
		out[n++] = &part->is.tank.oil;
		break;
	case LINE:
		out[n++] = &part->is.line.volume;
		out[n++] = &part->is.line.give;
		out[n++] = &part->is.line.pressure;
		break;
	case ACCUMULATOR:
		out[n++] = &part->is.accumulator.volume;
		out[n++] = &part->is.accumulator.gas;
		out[n++] = &part->is.accumulator.precharge;
		out[n++] = &part->is.accumulator.pressure;
		break;
	case VALVE:
		out[n++] = &part->is.valve.area;
		out[n++] = &part->is.valve.opens;
		out[n++] = &part->is.valve.band;
		break;
	case SPOOL:
		out[n++] = &part->is.spool.area;
		out[n++] = &part->is.spool.back;
		out[n++] = &part->is.spool.lap;
		out[n++] = &part->is.spool.leak;
		break;
	case MACHINE:
		out[n++] = &part->is.machine.displacement;
		out[n++] = &part->is.machine.efficiency;
		out[n++] = &part->is.machine.leak;
		out[n++] = &part->is.machine.cut_off;
		out[n++] = &part->is.machine.band;
		out[n++] = &part->is.machine.most;
		break;
	case CYLINDER:
		out[n++] = &part->is.cylinder.bore;
		out[n++] = &part->is.cylinder.rod;
		out[n++] = &part->is.cylinder.stroke;
		out[n++] = &part->is.cylinder.length;
		out[n++] = &part->is.cylinder.friction;
		out[n++] = &part->is.cylinder.leak;
		out[n++] = &part->is.cylinder.stop;
		break;
	case MASTER:
		out[n++] = &part->is.master.bore;
		out[n++] = &part->is.master.stroke;
		out[n++] = &part->is.master.spring;
		out[n++] = &part->is.master.port;
		break;
	case NOTHING:
	default:
		return 0;
	}
	if (is_node (part))
	{
		out[n++] = &part->pressure;
		out[n++] = &part->oil;
		out[n++] = &part->air;
		out[n++] = &part->hole;
		out[n++] = &part->leaked;
		out[n++] = &part->guess;
	}
	else
	{
		out[n++] = &part->set;
		out[n++] = &part->at;
		out[n++] = &part->speed;
		out[n++] = &part->reach;
	}
	/* what is read before the next step is what was read before */
	out[n++] = &part->now.pressure;
	out[n++] = &part->now.flow;
	out[n++] = &part->now.oil;
	out[n++] = &part->now.force;
	out[n++] = &part->now.by_speed;
	out[n++] = &part->now.by_length;
	out[n++] = &part->now.length;
	out[n++] = &part->now.watts;
	out[n++] = &part->now.heat;
	out[n++] = &part->now.leaked;
	return n;
}

static guint
list_ends (Part   *part,
           guint **out)
{
	guint n = 0;

	switch (part->which)
	{
	case VALVE:
		out[n++] = &part->is.valve.from;
		out[n++] = &part->is.valve.to;
		break;
	case SPOOL:
		out[n++] = &part->is.spool.pump;
		out[n++] = &part->is.spool.tank;
		out[n++] = &part->is.spool.a;
		out[n++] = &part->is.spool.b;
		break;
	case MACHINE:
		out[n++] = &part->is.machine.from;
		out[n++] = &part->is.machine.to;
		break;
	case CYLINDER:
		out[n++] = &part->is.cylinder.a;
		out[n++] = &part->is.cylinder.b;
		break;
	case MASTER:
		out[n++] = &part->is.master.line;
		out[n++] = &part->is.master.tank;
		break;
	case NOTHING:
	case TANK:
	case LINE:
	case ACCUMULATOR:
	default:
		break;
	}
	return n;
}

/* The numbers of the whole circuit. */
static guint
list_all (LrgHydraulics  *self,
          gdouble       **out)
{
	guint n = 0;

	out[n++] = &self->oil.density;
	out[n++] = &self->oil.bulk_modulus;
	out[n++] = &self->oil.viscosity_40;
	out[n++] = &self->oil.viscosity_100;
	out[n++] = &self->heating.celsius;
	out[n++] = &self->heating.ambient;
	out[n++] = &self->heating.metal;
	out[n++] = &self->heating.cooler;
	out[n++] = &self->ledger.given;
	out[n++] = &self->ledger.used;
	out[n++] = &self->ledger.stored;
	out[n++] = &self->ledger.heat;
	out[n++] = &self->ledger.spilled;
	out[n++] = &self->ledger.added;
	out[n++] = &self->ledger.leaked;
	out[n++] = &self->base;
	out[n++] = &self->turnover;
	return n;
}

/* what is one of two things, in one number */
static guint
get_choice (const Part *part)
{
	return part->which == VALVE ? (guint) part->is.valve.kind :
	       part->which == SPOOL ? (guint) part->is.spool.check :
	       part->which == MACHINE ? (guint) part->is.machine.motor : 0;
}

static void
lrg_hydraulics_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgHydraulics *self = LRG_HYDRAULICS (stateful);
	gdouble       *numbers[MOST_NUMBERS];
	guint         *ends[MOST_ENDS];
	guint          n;
	guint          i;
	guint          k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->parts->len);
	lrg_state_buffer_write_uint32 (buffer, (self->heating.on ? 1u : 0u) | (self->guessed ? 2u : 0u));
	n = list_all (self, numbers);
	for (k = 0; k < n; k++)
		lrg_state_buffer_write_double (buffer, *numbers[k]);
	for (i = 1; i < self->parts->len; i++)
	{
		Part *part = PART (self, i);

		lrg_state_buffer_write_uint32 (buffer, get_choice (part) << 8 | (guint) part->which);
		n = list_ends (part, ends);
		for (k = 0; k < n; k++)
			lrg_state_buffer_write_uint32 (buffer, *ends[k]);
		n = list_numbers (part, numbers);
		for (k = 0; k < n; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
	}
}

/* Whether what is not of its kind but of its state can be so. */
static gboolean
is_part_sane (LrgHydraulics *self,
              const Part    *part)
{
	const gdouble least = EMPTIEST - VOID_PASCAL;
	const gdouble most = 30.0 * self->oil.bulk_modulus;

	if (is_node (part))
	{
		if (!is_from (part->oil, -1e-9, 1e4) || !is_from (part->air, 0.0, part->which == TANK ? 0.0 : MOST_ROOM) || !is_from (part->hole, 0.0, 0.1) ||
		    !is_from (part->leaked, 0.0, 1e12) || !is_from (part->pressure, least, most) || !is_none_or (part->guess, least, most))
			return FALSE;
		return part->which == TANK ? is_tank_sane (&part->is.tank) :
		       part->which == LINE ? is_line_sane (&part->is.line) : is_accumulator_sane (&part->is.accumulator);
	}
	switch (part->which)
	{
	case VALVE:
		return is_valve_sane (&part->is.valve) && is_from (part->set, 0.0, 1.0);
	case SPOOL:
		return is_spool_sane (&part->is.spool) && is_from (part->set, -1.0, 1.0);
	case MACHINE:
		return is_machine_sane (&part->is.machine) && is_from (part->set, 0.0, 1.0) && is_from (part->speed, -1e6, 1e6);
	case CYLINDER:
		return is_cylinder_sane (&part->is.cylinder) && is_from (part->at, -2e5, 2e5) && is_from (part->reach, -2e5, 2e5) && is_from (part->speed, -1e4, 1e4);
	case MASTER:
		return is_master_sane (&part->is.master) && is_from (part->set, 0.0, 1e9) && is_from (part->reach, 0.0, part->is.master.stroke);
	case NOTHING:
	case TANK:
	case LINE:
	case ACCUMULATOR:
	default:
		return FALSE;
	}
}

static gboolean
read_part (LrgHydraulics  *self,
           LrgStateBuffer *buffer,
           Part           *part)
{
	gdouble    *numbers[MOST_NUMBERS];
	guint      *ends[MOST_ENDS];
	const guint it = lrg_state_buffer_read_uint32 (buffer);
	const guint choice = it >> 8;
	guint       n;
	guint       k;

	part->which = (Which) (it & 0xffu);
	if (part->which == NOTHING || (guint) part->which > MASTER || choice > (part->which == VALVE ? 2u : part->which == SPOOL || part->which == MACHINE ? 1u : 0u))
		return FALSE;
	n = list_ends (part, ends);
	for (k = 0; k < n; k++)
		*ends[k] = lrg_state_buffer_read_uint32 (buffer);
	n = list_numbers (part, numbers);
	for (k = 0; k < n; k++)
	{
		*numbers[k] = lrg_state_buffer_read_double (buffer);
		/* what runs over in the next step was never reckoned */
		if (!(fabs (*numbers[k]) <= 1e60))
			return FALSE;
	}
	if (part->which == VALVE)
		part->is.valve.kind = (LrgHydraulicValveKind) choice;
	else if (part->which == SPOOL)
		part->is.spool.check = choice != 0;
	else if (part->which == MACHINE)
		part->is.machine.motor = choice != 0;
	return is_part_sane (self, part);
}

static gboolean
lrg_hydraulics_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgHydraulics           *self = LRG_HYDRAULICS (stateful);
	const guint32            version = lrg_state_buffer_read_uint32 (buffer);
	const guint32            len = lrg_state_buffer_read_uint32 (buffer);
	const guint32            flags = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(LrgHydraulics) read = lrg_hydraulics_new ();
	gdouble                 *numbers[MOST_NUMBERS];
	gboolean                 sane;
	guint                    nodes = 0;
	guint                    n;
	guint                    i;
	guint                    k;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && len >= 1 && len <= LRG_HYDRAULICS_MOST + 1 && flags <= 3u;
	n = list_all (read, numbers);
	for (k = 0; sane && k < n; k++)
	{
		*numbers[k] = lrg_state_buffer_read_double (buffer);
		sane = fabs (*numbers[k]) <= 1e60;
	}
	sane = sane && is_oil_sane (&read->oil) && is_heating_sane (&read->heating) && read->turnover >= 0.0;
	read->heating.on = (flags & 1u) != 0;
	read->guessed = (flags & 2u) != 0;
	for (i = 1; sane && i < len; i++)
	{
		Part part;

		memset (&part, 0, sizeof part);
		/* the ends of a part are there before it */
		sane = read_part (read, buffer, &part) && has_ends (read, &part);
		if (sane && is_node (&part))
			sane = ++nodes <= LRG_HYDRAULICS_MOST_NODES;
		if (sane && part.which == MASTER)
			for (k = 1; k < read->parts->len; k++)
				sane = sane && !(PART (read, k)->which == MASTER && PART (read, k)->is.master.line == part.is.master.line);
		g_array_append_val (read->parts, part);
	}
	if (sane && !lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_STATE, "The state of a hydraulic circuit is damaged, or of version %u and not %u",
		             version, STATE_VERSION);
		return FALSE;
	}
	g_array_unref (self->parts);
	self->parts = g_steal_pointer (&read->parts);
	self->oil = read->oil;
	self->heating = read->heating;
	self->ledger = read->ledger;
	self->base = read->base;
	self->turnover = read->turnover;
	self->guessed = read->guessed;
	find_places (self);
	return TRUE;
}

static void
lrg_hydraulics_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_hydraulics_get_state_id;
	iface->save_state = lrg_hydraulics_save_state;
	iface->load_state = lrg_hydraulics_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_hydraulics_finalize (GObject *object)
{
	LrgHydraulics *self = LRG_HYDRAULICS (object);

	g_clear_pointer (&self->parts, g_array_unref);
	g_free (self->ducts);
	g_free (self->matrix);
	G_OBJECT_CLASS (lrg_hydraulics_parent_class)->finalize (object);
}

static void
lrg_hydraulics_class_init (LrgHydraulicsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_hydraulics_finalize;
}

static void
lrg_hydraulics_init (LrgHydraulics *self)
{
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	g_array_set_size (self->parts, 1);
	self->matrix = g_new0 (gdouble, LRG_HYDRAULICS_MOST_NODES * LRG_HYDRAULICS_MOST_NODES);
	(void) lrg_hydraulic_oil_init (&self->oil, LRG_HYDRAULIC_OIL_ISO_46);
	self->heating.celsius = self->heating.ambient = 40.0;
}

LrgHydraulics *
lrg_hydraulics_new (void)
{
	return g_object_new (LRG_TYPE_HYDRAULICS, NULL);
}
